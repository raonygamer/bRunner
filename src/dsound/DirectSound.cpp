#include <runner/dsound/DirectSound.hpp>

#include "Log.hpp"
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
        constexpr std::uint32_t OK = 0;
        constexpr std::uint32_t OutOfMemory = 0x8007000E;
        constexpr std::uint32_t DeviceSize = 0x40;
        // DSSPEAKER_ values, which repeat the console's audio setting.
        constexpr std::uint32_t SpeakersStereo = 0;
        constexpr std::uint32_t SpeakersMono = 1;
        constexpr std::uint32_t SpeakersSurround = 0x10002;
        constexpr std::uint32_t MaxEffects = 64;
        constexpr std::uint32_t MaxMixBins = 8;
    }

    void DirectSound::bind(Address address, std::uint32_t argumentCount, bjit::guest::HostFunction function)
    {
        m_Recompiler.BindFunction(address, std::move(function), bjit::guest::CallingConvention::Stdcall, argumentCount, game::LibraryTraits);
        m_Bound.push_back(address);
    }

    DirectSound::DirectSound(bjit::guest::Machine& recompiler, bkrnl::Kernel& kernel, apu::Mixer& mixer) :
        m_Recompiler(recompiler),
        m_Kernel(kernel),
        m_Mixer(mixer)
    {
        {
            const auto lock = m_Mixer.lock();
            m_Mixer.setPacketListener(this);
        }
        bindDevice();
        bindBuffers();
        bindStreams();
    }

    DirectSound::~DirectSound()
    {
        m_Recompiler.RequestStop();
        static_cast<void>(m_Recompiler.WaitForStop());
        for (const Address address : m_Bound)
        {
            static_cast<void>(m_Recompiler.UnbindFunction(address));
        }
        const auto lock = m_Mixer.lock();
        m_Mixer.setPacketListener(nullptr);
        for (const auto& [id, buffer] : m_Buffers)
        {
            m_Mixer.removeVoice(id);
            if (buffer.OwnedData)
            {
                m_Kernel.freeContiguous(buffer.OwnedData);
            }
            m_Kernel.freePool(id);
        }
        for (const auto& [id, stream] : m_Streams)
        {
            m_Mixer.removeVoice(id);
            m_Kernel.freePool(id);
        }
        for (const Address memory : m_EffectsMemory)
        {
            m_Kernel.freeContiguous(memory);
        }
        if (m_Device)
        {
            m_Kernel.freePool(m_Device);
        }
    }

    void DirectSound::readFormat(apu::Voice& voice, Address format)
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
                logLine("dsound: unsupported format {:#x}, played as PCM", wave.FormatTag);
            }
            to.Coding = wave.BitsPerSample == 8 ? apu::Encoding::PCM8 : apu::Encoding::PCM16;
        }
        voice.Filter.reset();
        voice.forgetDecoded();
    }

    // A null description resends the last filter (XDK 0x21F205), so nothing changes.
    void DirectSound::setFilter(apu::Voice& voice, Address description)
    {
        if (!description)
        {
            return;
        }
        const auto filter = bjit::guest::Load<layout::FilterDescription>(description);
        if (!voice.Filter.set(filter.Mode & 3, filter.Coefficients, voice.Is3D, voice.Format.Channels))
        {
            static bool s_Reported = false;
            if (!std::exchange(s_Reported, true))
            {
                logLine("dsound: filter mode {} unsupported", filter.Mode & 3);
            }
        }
    }

    // The voice's bins and their volumes; none listed is the front pair.
    void DirectSound::setMixBins(apu::Voice& voice, Address mixBins)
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
    void DirectSound::setMixBinVolumes(apu::Voice& voice, Address mixBins)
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
    Address DirectSound::describeEffectsImage(Address image, std::uint32_t size)
    {
        const auto read = [&](std::uint32_t offset) -> std::uint32_t
        {
            return offset <= size && size - offset >= 4 ? bjit::guest::Load<std::uint32_t>(image + offset) : 0;
        };
        const std::uint32_t at = layout::EffectsImage::Description + (read(layout::EffectsImage::SkipCount0) + read(layout::EffectsImage::SkipCount1)) * 4;
        const std::uint32_t count = std::min(read(at), MaxEffects);
        logLine("dsound: effects image, {} effects", count);
        const std::uint32_t descriptionSize = sizeof(layout::EffectImageDescription) + std::max(count, 1u) * sizeof(layout::EffectMap);
        const Address description = m_Kernel.allocateContiguous(descriptionSize);
        if (!description)
        {
            return 0;
        }
        m_EffectsMemory.push_back(description);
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
                const Address data = m_Kernel.allocateContiguous(allocated);
                if (data)
                {
                    m_EffectsMemory.push_back(data);
                    std::memset(bjit::guest::ToPointer<void>(data), 0, allocated);
                    bjit::guest::WriteMarks::Note(data, allocated);
                }
                map.Segments[segment] = { data, segmentSize };
            }
            bjit::guest::Store(description + sizeof(layout::EffectImageDescription) + effect * sizeof(layout::EffectMap), map);
        }
        return description;
    }

    void DirectSound::runCallbacks(CallFrame& frame, std::span<const Completion> callbacks)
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

    void DirectSound::bindDevice()
    {
        bind(symbols::DirectSoundCreate, 3, [this](CallFrame& frame)
        {
            const auto lock = m_Mixer.lock();
            if (!m_Device)
            {
                m_Device = m_Kernel.allocatePool(DeviceSize);
                if (!m_Device)
                {
                    frame.SetResult(OutOfMemory);
                    return;
                }
                std::memset(bjit::guest::ToPointer<void>(m_Device), 0, DeviceSize);
                bjit::guest::WriteMarks::Note(m_Device, DeviceSize);
                logLine("dsound: device created");
            }
            if (const Address out = frame.GetArgument(1))
            {
                bjit::guest::Store(out, m_Device);
            }
            frame.SetResult(OK);
        });
        // The device lives as long as bRunner: the title makes it once, its XMV player
        // makes and releases it around each video.
        bind(symbols::IDirectSound_Release, 1, [](CallFrame& frame)
        {
            frame.SetResult(0);
        });
        bind(symbols::DirectSoundUseLightHRTF, 0, [](CallFrame&)
        {
        });
        bind(symbols::DirectSoundDoWork, 0, [this](CallFrame& frame)
        {
            std::vector<Completion> callbacks;
            {
                const auto lock = m_Mixer.lock();
                callbacks.swap(m_Completions);
            }
            runCallbacks(frame, callbacks);
        });
        bind(symbols::IDirectSound_GetSpeakerConfig, 2, [this](CallFrame& frame)
        {
            const auto lock = m_Mixer.lock();
            auto config = SpeakersStereo;
            if (m_Mixer.surround())
            {
                config = SpeakersSurround;
            }
            else if (m_Mixer.mono())
            {
                config = SpeakersMono;
            }
            bjit::guest::Store(frame.GetArgument(1), config);
            frame.SetResult(OK);
        });
        bind(symbols::IDirectSound_EnableHeadphones, 2, [this](CallFrame& frame)
        {
            const auto lock = m_Mixer.lock();
            m_Mixer.setHeadphones(frame.GetArgument(1) != 0);
            frame.SetResult(OK);
        });
        bind(symbols::IDirectSound_SetMixBinHeadroom, 3, [this](CallFrame& frame)
        {
            const auto lock = m_Mixer.lock();
            m_Mixer.setBinHeadroom(frame.GetArgument(1), frame.GetArgument(2));
            frame.SetResult(OK);
        });
        bind(symbols::IDirectSound_SetI3DL2Listener, 3, [this](CallFrame& frame)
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
                const auto lock = m_Mixer.lock();
                m_Mixer.setReverb(values);
            }
            frame.SetResult(OK);
        });
        bind(symbols::IDirectSound_SetPosition, 5, [this](CallFrame& frame)
        {
            const auto lock = m_Mixer.lock();
            for (std::uint32_t i = 0; i < 3; i++)
            {
                m_Mixer.listener().Position[i] = std::bit_cast<float>(frame.GetArgument(1 + i));
            }
            frame.SetResult(OK);
        });
        bind(symbols::IDirectSound_SetOrientation, 8, [this](CallFrame& frame)
        {
            const auto lock = m_Mixer.lock();
            for (std::uint32_t i = 0; i < 3; i++)
            {
                m_Mixer.listener().Front[i] = std::bit_cast<float>(frame.GetArgument(1 + i));
                m_Mixer.listener().Top[i] = std::bit_cast<float>(frame.GetArgument(4 + i));
            }
            frame.SetResult(OK);
        });
        // Starts together every voice played or unpaused for a synchronized start.
        bind(symbols::IDirectSound_SynchPlayback, 1, [this](CallFrame& frame)
        {
            const auto lock = m_Mixer.lock();
            m_Mixer.startSynchronized();
            frame.SetResult(OK);
        });
        bind(symbols::IDirectSound_DownloadEffectsImage, 5, [this](CallFrame& frame)
        {
            const auto lock = m_Mixer.lock();
            const Address description = describeEffectsImage(frame.GetArgument(1), frame.GetArgument(2));
            if (const Address out = frame.GetArgument(4))
            {
                bjit::guest::Store(out, description);
            }
            frame.SetResult(description ? OK : OutOfMemory);
        });
        // Effect memory keeps nothing the title writes, so it reads as zero.
        bind(symbols::IDirectSound_GetEffectData, 5, [](CallFrame& frame)
        {
            if (const Address data = frame.GetArgument(3))
            {
                std::memset(bjit::guest::ToPointer<void>(data), 0, frame.GetArgument(4));
                bjit::guest::WriteMarks::Note(data, frame.GetArgument(4));
            }
            frame.SetResult(OK);
        });
        // Silent meters.
        bind(symbols::IDirectSound_GetOutputLevels, 3, [](CallFrame& frame)
        {
            if (const Address levels = frame.GetArgument(1))
            {
                std::memset(bjit::guest::ToPointer<void>(levels), 0, layout::OutputLevelsSize);
                bjit::guest::WriteMarks::Note(levels, layout::OutputLevelsSize);
            }
            frame.SetResult(OK);
        });
        // Settings the mixer does not reproduce: Doppler, distance and rolloff factors,
        // velocity and effect parameters. Each applies at once, so committing does nothing.
        for (const auto& [address, arguments] : {
                 std::pair{ symbols::IDirectSound_SetEffectData, 6u },
                 std::pair{ symbols::IDirectSound_CommitEffectData, 1u },
                 std::pair{ symbols::IDirectSound_CommitDeferredSettings, 1u },
                 std::pair{ symbols::IDirectSound_SetDopplerFactor, 3u },
                 std::pair{ symbols::IDirectSound_SetRolloffFactor, 3u },
                 std::pair{ symbols::IDirectSound_SetDistanceFactor, 3u },
                 std::pair{ symbols::IDirectSound_SetVelocity, 5u },
             })
        {
            bind(address, arguments, [](CallFrame& frame)
            {
                frame.SetResult(OK);
            });
        }
    }
}
