#include <runner/dsound/DirectSound.hpp>
#include <runner/dsound/Symbols.hpp>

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
        constexpr std::uint32_t Fail = 0x80004005;        ///< Generic failure returned to the title.
        constexpr std::uint32_t OutOfMemory = 0x8007000E; ///< The kernel could not allocate the requested object.
        /// Result for an operation incompatible with the current buffer.
        constexpr std::uint32_t InvalidCall = 0x88780032;
        constexpr std::uint32_t BufferObjectSize = 0x40; ///< Bytes allocated for the title-visible buffer handle.
        /// Upper bound on distance curve samples accepted from the title.
        constexpr std::uint32_t MaxRolloffPoints = 64;
        /// Repeat the loop region after the initial play region.
        constexpr std::uint32_t PlayLooping = 1;
        constexpr std::uint32_t PlayFromStart = 2;    ///< Rewind the cursor before starting playback.
        constexpr std::uint32_t PlaySynchronized = 4; ///< Wait for the device's synchronized start.
        /// Status bit for a running buffer.
        constexpr std::uint32_t StatusPlaying = 1;
        constexpr std::uint32_t StatusLooping = 4; ///< Status bit for a repeating buffer.
        /// The write cursor leads the play cursor by four ADPCM blocks' worth of frames.
        constexpr std::uint32_t WriteLeadFrames = 256;

        /// Selects initial attenuation from creation capabilities.
        ///
        /// @param flags Flags from the XDK creation descriptor.
        /// @return Unity for exempt voices, otherwise six decibels of attenuation.
        float HeadroomFor(std::uint32_t flags)
        {
            return flags & layout::Caps::NoDefaultHeadroom ? 1.0f : apu::GainOf(-600);
        }
    }

    void DirectSound::BindBuffers()
    {
        Bind(symbols::IDirectSound_CreateSoundBuffer, 4, [this](CallFrame& frame)
        {
            const auto description = bjit::guest::Load<layout::BufferDescription>(frame.GetArgument(1));
            const auto lock = mixer.Lock();
            const Address object = kernel.AllocatePool(BufferObjectSize);
            Address data = 0;
            if (object && description.BufferBytes)
            {
                data = kernel.AllocateContiguous(description.BufferBytes);
            }
            if (!object || (description.BufferBytes && !data))
            {
                if (object)
                {
                    kernel.FreePool(object);
                }
                frame.SetResult(OutOfMemory);
                return;
            }
            std::memset(bjit::guest::ToPointer<void>(object), 0, BufferObjectSize);
            bjit::guest::WriteMarks::Note(object, BufferObjectSize);
            if (data)
            {
                std::memset(bjit::guest::ToPointer<void>(data), 0, description.BufferBytes);
                bjit::guest::WriteMarks::Note(data, description.BufferBytes);
            }
            buffers[object] = Buffer{ .References = 1, .OwnedData = data };
            apu::Voice& voice = mixer.AddVoice(object);
            ReadFormat(voice, description.Format);
            SetMixBins(voice, description.MixBins);
            voice.Is3D = description.Flags & layout::Caps::Control3D;
            voice.Headroom = HeadroomFor(description.Flags);
            voice.Data = data;
            voice.Bytes = voice.PlayLength = voice.LoopLength = description.BufferBytes;
            bjit::guest::Store(frame.GetArgument(2), object);
            frame.SetResult(OK);
        });

        // The buffer methods: each finds the buffer's voice under the lock, or fails.
        const auto method = [this](Address address, std::uint32_t arguments, auto function)
        {
            Bind(address, arguments, [this, function](CallFrame& frame)
            {
                const auto lock = mixer.Lock();
                const Address object = frame.GetArgument(0);
                const auto buffer = buffers.find(object);
                apu::Voice* const voice = mixer.FindVoice(object);
                if (buffer == buffers.end() || !voice)
                {
                    frame.SetResult(Fail);
                    return;
                }
                frame.SetResult(function(frame, buffer->second, *voice));
            });
        };

        method(symbols::IDirectSoundBuffer_Release, 1, [this](CallFrame& frame, Buffer& buffer, apu::Voice&) -> std::uint32_t
        {
            if (--buffer.References > 0)
            {
                return buffer.References;
            }
            const Address object = frame.GetArgument(0);
            mixer.RemoveVoice(object);
            if (buffer.OwnedData)
            {
                kernel.FreeContiguous(buffer.OwnedData);
            }
            buffers.erase(object);
            kernel.FreePool(object);
            return 0;
        });
        method(symbols::IDirectSoundBuffer_SetBufferData, 3, [this](CallFrame& frame, Buffer& buffer, apu::Voice& voice) -> std::uint32_t
        {
            const Address data = frame.GetArgument(1);
            const std::uint32_t bytes = frame.GetArgument(2);
            if (data == voice.Data && bytes == voice.Bytes)
            {
                return OK;
            }
            if (buffer.OwnedData && buffer.OwnedData != data)
            {
                kernel.FreeContiguous(buffer.OwnedData);
                buffer.OwnedData = 0;
            }
            voice.Data = data;
            // A size with no data: the buffer's own memory.
            if (!data && bytes)
            {
                voice.Data = buffer.OwnedData = kernel.AllocateContiguous(bytes);
                if (!voice.Data)
                {
                    voice.Bytes = voice.PlayLength = voice.LoopLength = 0;
                    return OutOfMemory;
                }
                std::memset(bjit::guest::ToPointer<void>(voice.Data), 0, bytes);
                bjit::guest::WriteMarks::Note(voice.Data, bytes);
            }
            voice.ResetFilters();
            voice.ForgetDecoded();
            voice.Bytes = voice.PlayLength = voice.LoopLength = bytes;
            voice.PlayStart = voice.LoopStart = 0;
            voice.Position = 0;
            return OK;
        });
        method(symbols::IDirectSoundBuffer_SetFormat, 2, [this](CallFrame& frame, Buffer&, apu::Voice& voice) -> std::uint32_t
        {
            ReadFormat(voice, frame.GetArgument(1));
            // The library sets the pitch back to the new format's own rate.
            voice.Frequency = 0;
            return OK;
        });
        method(symbols::IDirectSoundBuffer_Play, 4, [](CallFrame& frame, Buffer&, apu::Voice& voice) -> std::uint32_t
        {
            const std::uint32_t flags = frame.GetArgument(3);
            if (!voice.Playing || flags & PlayFromStart)
            {
                voice.ResetPlayback();
            }
            if (flags & PlayFromStart)
            {
                voice.Position = 0;
            }
            voice.Playing = true;
            voice.Looping = flags & PlayLooping;
            voice.Synchronized = flags & PlaySynchronized;
            return OK;
        });
        // StopEx's release envelope is not reproduced: both stop at once.
        method(symbols::IDirectSoundBuffer_Stop, 1, [](CallFrame&, Buffer&, apu::Voice& voice) -> std::uint32_t
        {
            voice.Playing = false;
            return OK;
        });
        method(symbols::IDirectSoundBuffer_StopEx, 4, [](CallFrame&, Buffer&, apu::Voice& voice) -> std::uint32_t
        {
            voice.Playing = false;
            return OK;
        });
        // In bytes; a length of 0 plays to the end. The loop becomes the whole region.
        method(symbols::IDirectSoundBuffer_SetPlayRegion, 3, [this](CallFrame& frame, Buffer& buffer, apu::Voice& voice) -> std::uint32_t
        {
            const std::uint32_t start = frame.GetArgument(1);
            const std::uint32_t length = frame.GetArgument(2);
            if (start > voice.Bytes || length > voice.Bytes - start)
            {
                // The wave driver subtracts the shared buffer base even for a bank
                // allocated separately. Reconstruct the title address in 32 bits.
                const Address address = voice.Data + start;
                const auto covers = [address, length](const SampleBank& bank)
                {
                    return bank.Contains(address, length);
                };
                if (!voice.Data || buffer.OwnedData || !std::ranges::any_of(sampleBanks, covers))
                {
                    return InvalidCall;
                }
            }
            voice.PlayStart = start;
            voice.PlayLength = voice.LoopLength = length ? length : voice.Bytes - start;
            voice.LoopStart = 0;
            voice.Position = 0;
            voice.ForgetDecoded();
            return OK;
        });
        method(symbols::IDirectSoundBuffer_SetLoopRegion, 3, [](CallFrame& frame, Buffer&, apu::Voice& voice) -> std::uint32_t
        {
            const std::uint32_t start = frame.GetArgument(1);
            const std::uint32_t length = frame.GetArgument(2);
            if (start > voice.PlayLength || length > voice.PlayLength - start)
            {
                return InvalidCall;
            }
            voice.LoopStart = start;
            voice.LoopLength = length ? length : voice.PlayLength - start;
            return OK;
        });
        method(symbols::IDirectSoundBuffer_GetStatus, 2, [](CallFrame& frame, Buffer&, apu::Voice& voice) -> std::uint32_t
        {
            std::uint32_t status = 0;
            if (voice.Playing)
            {
                status |= StatusPlaying | (voice.Looping ? StatusLooping : 0);
            }
            bjit::guest::Store(frame.GetArgument(1), status);
            return OK;
        });
        method(symbols::IDirectSoundBuffer_GetCurrentPosition, 3, [](CallFrame& frame, Buffer&, apu::Voice& voice) -> std::uint32_t
        {
            const std::uint32_t play = voice.BytesOf(static_cast<std::uint32_t>(voice.Position));
            if (const Address out = frame.GetArgument(1))
            {
                bjit::guest::Store(out, play);
            }
            if (const Address out = frame.GetArgument(2))
            {
                bjit::guest::Store(out, voice.PlayLength ? (play + voice.BytesOf(WriteLeadFrames)) % voice.PlayLength : 0u);
            }
            return OK;
        });
        method(symbols::IDirectSoundBuffer_SetCurrentPosition, 2, [](CallFrame& frame, Buffer&, apu::Voice& voice) -> std::uint32_t
        {
            voice.Position = voice.FramesOf(frame.GetArgument(1));
            return OK;
        });
        method(symbols::IDirectSoundBuffer_SetVolume, 2, [](CallFrame& frame, Buffer&, apu::Voice& voice) -> std::uint32_t
        {
            voice.Volume = apu::GainOf(static_cast<std::int32_t>(frame.GetArgument(1)));
            return OK;
        });
        method(symbols::IDirectSoundBuffer_SetHeadroom, 2, [](CallFrame& frame, Buffer&, apu::Voice& voice) -> std::uint32_t
        {
            voice.Headroom = apu::GainOf(-static_cast<std::int32_t>(frame.GetArgument(1)));
            return OK;
        });
        method(symbols::IDirectSoundBuffer_SetFrequency, 2, [](CallFrame& frame, Buffer&, apu::Voice& voice) -> std::uint32_t
        {
            voice.Frequency = frame.GetArgument(1);
            return OK;
        });
        method(symbols::IDirectSoundBuffer_SetFilter, 2, [this](CallFrame& frame, Buffer&, apu::Voice& voice) -> std::uint32_t
        {
            SetFilter(voice, frame.GetArgument(1));
            return OK;
        });
        method(symbols::IDirectSoundBuffer_SetMixBins, 2, [this](CallFrame& frame, Buffer&, apu::Voice& voice) -> std::uint32_t
        {
            SetMixBins(voice, frame.GetArgument(1));
            return OK;
        });
        method(symbols::IDirectSoundBuffer_SetMixBinVolumes, 2, [this](CallFrame& frame, Buffer&, apu::Voice& voice) -> std::uint32_t
        {
            SetMixBinVolumes(voice, frame.GetArgument(1));
            return OK;
        });
        // Cones are not reproduced: BLACK keeps them at 360 degrees (0x8EEEF), which attenuate nothing.
        method(symbols::IDirectSoundBuffer_SetAllParameters, 3, [](CallFrame& frame, Buffer&, apu::Voice& voice) -> std::uint32_t
        {
            const Address address = frame.GetArgument(1);
            layout::Buffer3D parameters{};
            const std::uint32_t size = bjit::guest::Load<std::uint32_t>(address);
            std::memcpy(&parameters, bjit::guest::ToPointer<const void>(address), std::min<std::uint32_t>(std::max(size, layout::Buffer3DBaseSize), sizeof(parameters)));
            std::copy_n(parameters.Position, 3, voice.Position3D);
            std::copy_n(parameters.Velocity, 3, voice.Velocity3D);
            voice.MinDistance = parameters.MinDistance;
            voice.MaxDistance = parameters.MaxDistance;
            voice.Mode3D = parameters.Mode;
            if (size >= sizeof(parameters))
            {
                voice.DistanceFactor = parameters.DistanceFactor;
                voice.RolloffFactor = parameters.RolloffFactor;
                voice.DopplerFactor = parameters.DopplerFactor;
            }
            return OK;
        });
        method(symbols::IDirectSoundBuffer_SetRolloffCurve, 4, [](CallFrame& frame, Buffer&, apu::Voice& voice) -> std::uint32_t
        {
            const Address points = frame.GetArgument(1);
            const std::uint32_t count = points ? std::min(frame.GetArgument(2), MaxRolloffPoints) : 0;
            voice.RolloffCurve.resize(count);
            for (std::uint32_t i = 0; i < count; i++)
            {
                voice.RolloffCurve[i] = bjit::guest::Load<float>(points + i * 4);
            }
            return OK;
        });
        // The voice keeps its own mix bins.
        method(symbols::IDirectSoundBuffer_SetOutputBuffer, 2, [](CallFrame&, Buffer&, apu::Voice&) -> std::uint32_t
        {
            return OK;
        });
        method(symbols::IDirectSoundBuffer_SetI3DL2Source, 3, [](CallFrame& frame, Buffer&, apu::Voice& voice) -> std::uint32_t
        {
            const auto source = bjit::guest::Load<layout::I3DL2Source>(frame.GetArgument(1));
            voice.I3DL2 = {
                .Direct = source.Direct,
                .DirectHF = source.DirectHF,
                .Room = source.Room,
                .RoomHF = source.RoomHF,
                .RoomRolloff = source.RoomRolloff,
                .ObstructionHF = source.ObstructionHF,
                .ObstructionLFRatio = source.ObstructionLFRatio,
                .OcclusionHF = source.OcclusionHF,
                .OcclusionLFRatio = source.OcclusionLFRatio
            };
            return OK;
        });
    }
}
