#include <runner/dsound/DirectSound.hpp>

#include <runner/Log.hpp>
#include <runner/dsound/Symbols.hpp>
#include <runner/game/Bindings.hpp>

#include <algorithm>
#include <bit>
#include <cstring>

namespace runner::dsound
{
    using bjit::guest::Address;
    using bjit::guest::CallFrame;

    namespace
    {
        constexpr std::uint32_t OK = 0;                   ///< Successful DirectSound result.
        constexpr std::uint32_t OutOfMemory = 0x8007000E; ///< The kernel could not allocate the requested object.
        constexpr std::uint32_t DeviceSize = 0x40;        ///< Kernel pool allocation in bytes for the title-visible device.
        /// Console configuration for two independent channels.
        constexpr std::uint32_t SpeakersStereo = 0;
        constexpr std::uint32_t SpeakersMono = 1;           ///< Console configuration for duplicated mono output.
        constexpr std::uint32_t SpeakersSurround = 0x10002; ///< Console configuration for 5.1 output.
        constexpr std::uint32_t MaxEffects = 64;            ///< Bound on per-effect mappings in an uploaded DSP image.
        constexpr std::uint32_t MaxMixBins = 8;             ///< Maximum number of destinations installed for one voice.
    }

    void DirectSound::Bind(Address address, std::uint32_t argumentCount, bjit::guest::HostFunction function)
    {
        machine.BindFunction(address, std::move(function), bjit::guest::CallingConvention::Stdcall, argumentCount, game::LibraryTraits);
        bound.push_back(address);
    }

    DirectSound::DirectSound(bjit::guest::Machine& guestMachine, bkrnl::Kernel& guestKernel, apu::Mixer& audioMixer) :
        machine(guestMachine),
        kernel(guestKernel),
        mixer(audioMixer)
    {
        {
            const auto lock = mixer.Lock();
            mixer.SetPacketListener(this);
        }
        BindDevice();
        BindBuffers();
        BindStreams();
    }

    DirectSound::~DirectSound()
    {
        machine.RequestStop();
        static_cast<void>(machine.WaitForStop());
        for (const Address address : bound)
        {
            static_cast<void>(machine.UnbindFunction(address));
        }
        const auto lock = mixer.Lock();
        mixer.SetPacketListener(nullptr);
        for (const auto& [id, buffer] : buffers)
        {
            mixer.RemoveVoice(id);
            if (buffer.OwnedData)
            {
                kernel.FreeContiguous(buffer.OwnedData);
            }
            kernel.FreePool(id);
        }
        for (const auto& [id, stream] : streams)
        {
            mixer.RemoveVoice(id);
            kernel.FreePool(id);
        }
        for (const auto& bank : sampleBanks)
        {
            static_cast<void>(machine.ReleaseMemory(bank.Data));
        }
        for (const Address memory : effectsMemory)
        {
            kernel.FreeContiguous(memory);
        }
        if (device)
        {
            kernel.FreePool(device);
        }
    }

    Address DirectSound::AllocateSampleBank(std::uint32_t bytes)
    {
        // SetPlayRegion needs only guest addresses. Keep extra PCM above the
        // physical window so it never competes with the menu XMV for console RAM.
        if (!bytes || bytes > SampleBank::Limit - SampleBank::Start)
        {
            return 0;
        }
        const auto data = machine.ReserveMemory(SampleBank::Start, SampleBank::Limit, bytes);
        if (!data)
        {
            return 0;
        }
        if (!machine.CommitMemory(*data, bytes))
        {
            static_cast<void>(machine.ReleaseMemory(*data));
            return 0;
        }
        const auto lock = mixer.Lock();
        sampleBanks.push_back({ *data, bytes });
        return *data;
    }

    void DirectSound::ReadFormat(apu::Voice& voice, Address format)
    {
        if (!format)
        {
            return;
        }
        const auto wave = bjit::guest::Load<layout::WaveFormat>(format);
        apu::SampleFormat& to = voice.Format;
        to.Channels = std::max<std::uint16_t>(wave.Channels, 1);
        to.Rate = wave.SamplesPerSecond;
        to.BlockAlign = std::max<std::uint16_t>(wave.BlockAlign, 1);
        if (wave.FormatTag == layout::WaveFormat::XboxADPCM)
        {
            to.Coding = apu::Encoding::XboxADPCM;
        }
        else
        {
            if (wave.FormatTag != layout::WaveFormat::PCM)
            {
                LogLine("dsound: unsupported format {:#x}, played as PCM", wave.FormatTag);
            }
            to.Coding = wave.BitsPerSample == 8 ? apu::Encoding::PCM8 : apu::Encoding::PCM16;
        }
        voice.ResetFilters();
        voice.ForgetDecoded();
    }

    // A null description resends the last filter (XDK 0x21F205), so nothing changes.
    void DirectSound::SetFilter(apu::Voice& voice, Address description)
    {
        if (!description)
        {
            return;
        }
        const auto filter = bjit::guest::Load<layout::FilterDescription>(description);
        if (!voice.Filter.Set(filter.Mode & 3, filter.Coefficients, voice.Is3D, voice.Format.Channels))
        {
            static bool Reported = false;
            if (!std::exchange(Reported, true))
            {
                LogLine("dsound: filter mode {} unsupported", filter.Mode & 3);
            }
        }
    }

    // The voice's bins and their volumes; none listed is the front pair.
    void DirectSound::SetMixBins(apu::Voice& voice, Address mixBins)
    {
        voice.BinCount = 0;
        if (!mixBins)
        {
            return;
        }
        const auto bins = bjit::guest::Load<layout::MixBins>(mixBins);
        const std::uint32_t count = std::min(bins.Count, MaxMixBins);
        for (std::uint32_t i = 0; i < count; i++)
        {
            const auto pair = bjit::guest::Load<layout::MixBinVolumePair>(bins.Pairs + i * sizeof(layout::MixBinVolumePair));
            const std::uint32_t bin = pair.MixBin & (apu::MixBinCount - 1);
            voice.Bins[i] = static_cast<std::uint8_t>(bin);
            voice.BinVolumes[bin] = pair.Volume;
        }
        voice.BinCount = static_cast<std::uint8_t>(count);
    }

    // Volumes only; the bins stay.
    void DirectSound::SetMixBinVolumes(apu::Voice& voice, Address mixBins)
    {
        if (!mixBins)
        {
            return;
        }
        const auto bins = bjit::guest::Load<layout::MixBins>(mixBins);
        const std::uint32_t count = std::min(bins.Count, apu::MixBinCount);
        for (std::uint32_t i = 0; i < count; i++)
        {
            const auto pair = bjit::guest::Load<layout::MixBinVolumePair>(bins.Pairs + i * sizeof(layout::MixBinVolumePair));
            voice.BinVolumes[pair.MixBin & (apu::MixBinCount - 1)] = pair.Volume;
        }
    }

    // Effects run on the console's DSP; of those only BLACK's I3DL2 reverb is reproduced,
    // by the mixer. The description keeps the image's effect list, so that the title finds
    // its effects, and points every segment at zeroed memory.
    Address DirectSound::DescribeEffectsImage(Address image, std::uint32_t size)
    {
        const auto read = [&](std::uint32_t offset) -> std::uint32_t
        {
            return offset <= size && size - offset >= 4 ? bjit::guest::Load<std::uint32_t>(image + offset) : 0;
        };
        const std::uint32_t at = layout::EffectsImage::Description + (read(layout::EffectsImage::SkipCount0) + read(layout::EffectsImage::SkipCount1)) * 4;
        const std::uint32_t count = std::min(read(at), MaxEffects);
        LogLine("dsound: effects image, {} effects", count);
        const std::uint32_t descriptionSize = sizeof(layout::EffectImageDescription) + std::max(count, 1u) * sizeof(layout::EffectMap);
        const Address description = kernel.AllocateContiguous(descriptionSize);
        if (!description)
        {
            return 0;
        }
        effectsMemory.push_back(description);
        std::memset(bjit::guest::ToPointer<void>(description), 0, descriptionSize);
        bjit::guest::WriteMarks::Note(description, descriptionSize);
        bjit::guest::Store(description, layout::EffectImageDescription{ count, read(at + offsetof(layout::EffectImageDescription, TotalScratchSize)) });
        for (std::uint32_t effect = 0; effect < count; effect++)
        {
            const std::uint32_t source = at + sizeof(layout::EffectImageDescription) + effect * sizeof(layout::EffectMap);
            layout::EffectMap map{};
            for (std::uint32_t segment = 0; segment < std::size(map.Segments); segment++)
            {
                const std::uint32_t segmentSize = read(source + segment * sizeof(layout::EffectMap::Segment) + offsetof(layout::EffectMap::Segment, Size));
                const std::uint32_t allocated = std::max(segmentSize, 0x40u);
                const Address data = kernel.AllocateContiguous(allocated);
                if (data)
                {
                    effectsMemory.push_back(data);
                    std::memset(bjit::guest::ToPointer<void>(data), 0, allocated);
                    bjit::guest::WriteMarks::Note(data, allocated);
                }
                map.Segments[segment] = { data, segmentSize };
            }
            bjit::guest::Store(description + sizeof(layout::EffectImageDescription) + effect * sizeof(layout::EffectMap), map);
        }
        return description;
    }

    void DirectSound::RunCallbacks(CallFrame& frame, std::span<const Completion> callbacks)
    {
        for (const Completion& completion : callbacks)
        {
            const std::uint32_t arguments[] = { completion.Context, completion.PacketContext, completion.Status };
            const bjit::guest::CallResult result = frame.Call(completion.Callback, arguments);
            if (result.Status != bjit::guest::CallStatus::Returned)
            {
                return;
            }
        }
    }

    void DirectSound::BindDevice()
    {
        Bind(symbols::DirectSoundCreate, 3, [this](CallFrame& frame)
        {
            const auto lock = mixer.Lock();
            if (!device)
            {
                device = kernel.AllocatePool(DeviceSize);
                if (!device)
                {
                    frame.SetResult(OutOfMemory);
                    return;
                }
                std::memset(bjit::guest::ToPointer<void>(device), 0, DeviceSize);
                bjit::guest::WriteMarks::Note(device, DeviceSize);
                LogLine("dsound: device created");
            }
            if (const Address out = frame.GetArgument(1))
            {
                bjit::guest::Store(out, device);
            }
            frame.SetResult(OK);
        });
        // The device lives as long as bRunner: the title makes it once, its XMV player
        // makes and releases it around each video.
        Bind(symbols::IDirectSound_Release, 1, [](CallFrame& frame)
        {
            frame.SetResult(0);
        });
        Bind(symbols::DirectSoundUseLightHRTF, 0, [](CallFrame&)
        {
        });
        Bind(symbols::DirectSoundDoWork, 0, [this](CallFrame& frame)
        {
            std::vector<Completion> callbacks;
            {
                const auto lock = mixer.Lock();
                callbacks.swap(completions);
            }
            RunCallbacks(frame, callbacks);
        });
        Bind(symbols::IDirectSound_GetSpeakerConfig, 2, [this](CallFrame& frame)
        {
            const auto lock = mixer.Lock();
            auto config = SpeakersStereo;
            if (mixer.IsSurround())
            {
                config = SpeakersSurround;
            }
            else if (mixer.IsMono())
            {
                config = SpeakersMono;
            }
            bjit::guest::Store(frame.GetArgument(1), config);
            frame.SetResult(OK);
        });
        Bind(symbols::IDirectSound_EnableHeadphones, 2, [this](CallFrame& frame)
        {
            const auto lock = mixer.Lock();
            mixer.SetHeadphones(frame.GetArgument(1) != 0);
            frame.SetResult(OK);
        });
        Bind(symbols::IDirectSound_SetMixBinHeadroom, 3, [this](CallFrame& frame)
        {
            const auto lock = mixer.Lock();
            mixer.SetBinHeadroom(frame.GetArgument(1), frame.GetArgument(2));
            frame.SetResult(OK);
        });
        Bind(symbols::IDirectSound_SetI3DL2Listener, 3, [this](CallFrame& frame)
        {
            const Address address = frame.GetArgument(1);
            if (address)
            {
                const auto listener = bjit::guest::Load<layout::I3DL2Listener>(address);
                apu::Reverb::Listener values{};
                for (std::uint32_t i = 0; i < layout::I3DL2Listener::ValueCount; i++)
                {
                    const std::uint32_t value = listener.Values[i];
                    const bool integer = (layout::I3DL2Listener::IntegerValues >> i & 1) != 0;
                    values.Values[i] = integer ? float(static_cast<std::int32_t>(value)) : std::bit_cast<float>(value);
                }
                const auto lock = mixer.Lock();
                mixer.SetReverb(values);
                mixer.GetListener().HFReference = values.Values[layout::I3DL2Listener::HFReference];
            }
            frame.SetResult(OK);
        });
        Bind(symbols::IDirectSound_SetPosition, 5, [this](CallFrame& frame)
        {
            const auto lock = mixer.Lock();
            for (std::uint32_t i = 0; i < 3; i++)
            {
                mixer.GetListener().Position[i] = std::bit_cast<float>(frame.GetArgument(1 + i));
            }
            frame.SetResult(OK);
        });
        Bind(symbols::IDirectSound_SetOrientation, 8, [this](CallFrame& frame)
        {
            const auto lock = mixer.Lock();
            for (std::uint32_t i = 0; i < 3; i++)
            {
                mixer.GetListener().Front[i] = std::bit_cast<float>(frame.GetArgument(1 + i));
                mixer.GetListener().Top[i] = std::bit_cast<float>(frame.GetArgument(4 + i));
            }
            frame.SetResult(OK);
        });
        // Starts together every voice played or unpaused for a synchronized start.
        Bind(symbols::IDirectSound_SynchPlayback, 1, [this](CallFrame& frame)
        {
            const auto lock = mixer.Lock();
            mixer.StartSynchronized();
            frame.SetResult(OK);
        });
        Bind(symbols::IDirectSound_DownloadEffectsImage, 5, [this](CallFrame& frame)
        {
            const auto lock = mixer.Lock();
            const Address description = DescribeEffectsImage(frame.GetArgument(1), frame.GetArgument(2));
            if (const Address out = frame.GetArgument(4))
            {
                bjit::guest::Store(out, description);
            }
            frame.SetResult(description ? OK : OutOfMemory);
        });
        // Effect memory keeps nothing the title writes, so it reads as zero.
        Bind(symbols::IDirectSound_GetEffectData, 5, [](CallFrame& frame)
        {
            if (const Address data = frame.GetArgument(3))
            {
                std::memset(bjit::guest::ToPointer<void>(data), 0, frame.GetArgument(4));
                bjit::guest::WriteMarks::Note(data, frame.GetArgument(4));
            }
            frame.SetResult(OK);
        });
        // Silent meters.
        Bind(symbols::IDirectSound_GetOutputLevels, 3, [](CallFrame& frame)
        {
            if (const Address levels = frame.GetArgument(1))
            {
                std::memset(bjit::guest::ToPointer<void>(levels), 0, layout::OutputLevelsSize);
                bjit::guest::WriteMarks::Note(levels, layout::OutputLevelsSize);
            }
            frame.SetResult(OK);
        });
        Bind(symbols::IDirectSound_SetVelocity, 5, [this](CallFrame& frame)
        {
            const auto lock = mixer.Lock();
            for (std::uint32_t i = 0; i < 3; i++)
            {
                mixer.GetListener().Velocity[i] = std::bit_cast<float>(frame.GetArgument(1 + i));
            }
            frame.SetResult(OK);
        });
        // The listener's factors, by which each voice's own are multiplied.
        for (const auto& [address, factor] : {
                 std::pair{ symbols::IDirectSound_SetDistanceFactor, &apu::Listener3D::DistanceFactor },
                 std::pair{ symbols::IDirectSound_SetRolloffFactor, &apu::Listener3D::RolloffFactor },
                 std::pair{ symbols::IDirectSound_SetDopplerFactor, &apu::Listener3D::DopplerFactor },
             })
        {
            Bind(address, 3, [this, factor](CallFrame& frame)
            {
                const auto lock = mixer.Lock();
                mixer.GetListener().*factor = std::bit_cast<float>(frame.GetArgument(1));
                frame.SetResult(OK);
            });
        }
        // Effect parameters, which the mixer does not reproduce. Each setting applies at once,
        // so committing does nothing.
        for (const auto& [address, arguments] : {
                 std::pair{ symbols::IDirectSound_SetEffectData, 6u },
                 std::pair{ symbols::IDirectSound_CommitEffectData, 1u },
                 std::pair{ symbols::IDirectSound_CommitDeferredSettings, 1u },
             })
        {
            Bind(address, arguments, [](CallFrame& frame)
            {
                frame.SetResult(OK);
            });
        }
    }
}
