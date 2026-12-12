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
        constexpr std::uint32_t OK = 0;
        constexpr std::uint32_t Fail = 0x80004005;
        constexpr std::uint32_t OutOfMemory = 0x8007000E;
        constexpr std::uint32_t InvalidCall = 0x88780032;
        constexpr std::uint32_t BufferObjectSize = 0x40;
        constexpr std::uint32_t MaxRolloffPoints = 64;
        // DSBPLAY_ flags.
        constexpr std::uint32_t PlayLooping = 1;
        constexpr std::uint32_t PlayFromStart = 2;
        constexpr std::uint32_t PlaySynchronized = 4;
        // DSBSTATUS_ flags.
        constexpr std::uint32_t StatusPlaying = 1;
        constexpr std::uint32_t StatusLooping = 4;
        // The write cursor leads the play cursor by four ADPCM blocks' worth of frames.
        constexpr std::uint32_t WriteLeadFrames = 256;

        float headroomFor(std::uint32_t flags)
        {
            return flags & layout::Caps::NoDefaultHeadroom ? 1.0f : apu::gainOf(-600);
        }
    }

    void DirectSound::bindBuffers()
    {
        bind(symbols::IDirectSound_CreateSoundBuffer, 4, [this](CallFrame& frame)
        {
            const auto description = bjit::guest::Load<layout::BufferDescription>(frame.GetArgument(1));
            const auto lock = m_Mixer.lock();
            const Address object = m_Kernel.allocatePool(BufferObjectSize);
            Address data = 0;
            if (object && description.BufferBytes)
            {
                data = m_Kernel.allocateContiguous(description.BufferBytes);
            }
            if (!object || (description.BufferBytes && !data))
            {
                if (object)
                {
                    m_Kernel.freePool(object);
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
            m_Buffers[object] = Buffer{ .References = 1, .OwnedData = data };
            apu::Voice& voice = m_Mixer.addVoice(object);
            readFormat(voice, description.Format);
            setMixBins(voice, description.MixBins);
            voice.Is3D = description.Flags & layout::Caps::Control3D;
            voice.Headroom = headroomFor(description.Flags);
            voice.Data = data;
            voice.Bytes = voice.PlayLength = voice.LoopLength = description.BufferBytes;
            bjit::guest::Store(frame.GetArgument(2), object);
            frame.SetResult(OK);
        });

        // The buffer methods: each finds the buffer's voice under the lock, or fails.
        const auto method = [this](Address address, std::uint32_t arguments, auto function)
        {
            bind(address, arguments, [this, function](CallFrame& frame)
            {
                const auto lock = m_Mixer.lock();
                const Address object = frame.GetArgument(0);
                const auto buffer = m_Buffers.find(object);
                apu::Voice* const voice = m_Mixer.findVoice(object);
                if (buffer == m_Buffers.end() || !voice)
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
            m_Mixer.removeVoice(object);
            if (buffer.OwnedData)
            {
                m_Kernel.freeContiguous(buffer.OwnedData);
            }
            m_Buffers.erase(object);
            m_Kernel.freePool(object);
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
                m_Kernel.freeContiguous(buffer.OwnedData);
                buffer.OwnedData = 0;
            }
            voice.Data = data;
            // A size with no data: the buffer's own memory.
            if (!data && bytes)
            {
                voice.Data = buffer.OwnedData = m_Kernel.allocateContiguous(bytes);
                if (!voice.Data)
                {
                    voice.Bytes = voice.PlayLength = voice.LoopLength = 0;
                    return OutOfMemory;
                }
                std::memset(bjit::guest::ToPointer<void>(voice.Data), 0, bytes);
                bjit::guest::WriteMarks::Note(voice.Data, bytes);
            }
            voice.Filter.reset();
            voice.forgetDecoded();
            voice.Bytes = voice.PlayLength = voice.LoopLength = bytes;
            voice.PlayStart = voice.LoopStart = 0;
            voice.Position = 0;
            return OK;
        });
        method(symbols::IDirectSoundBuffer_SetFormat, 2, [this](CallFrame& frame, Buffer&, apu::Voice& voice) -> std::uint32_t
        {
            readFormat(voice, frame.GetArgument(1));
            // The library sets the pitch back to the new format's own rate.
            voice.Frequency = 0;
            return OK;
        });
        method(symbols::IDirectSoundBuffer_Play, 4, [](CallFrame& frame, Buffer&, apu::Voice& voice) -> std::uint32_t
        {
            const std::uint32_t flags = frame.GetArgument(3);
            if (!voice.Playing || flags & PlayFromStart)
            {
                voice.Filter.reset();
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
        method(symbols::IDirectSoundBuffer_SetPlayRegion, 3, [](CallFrame& frame, Buffer&, apu::Voice& voice) -> std::uint32_t
        {
            const std::uint32_t start = frame.GetArgument(1);
            const std::uint32_t length = frame.GetArgument(2);
            if (start > voice.Bytes || length > voice.Bytes - start)
            {
                return InvalidCall;
            }
            voice.PlayStart = start;
            voice.PlayLength = voice.LoopLength = length ? length : voice.Bytes - start;
            voice.LoopStart = 0;
            voice.Position = 0;
            voice.forgetDecoded();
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
            const std::uint32_t play = voice.bytesOf(static_cast<std::uint32_t>(voice.Position));
            if (const Address out = frame.GetArgument(1))
            {
                bjit::guest::Store(out, play);
            }
            if (const Address out = frame.GetArgument(2))
            {
                bjit::guest::Store(out, voice.PlayLength ? (play + voice.bytesOf(WriteLeadFrames)) % voice.PlayLength : 0u);
            }
            return OK;
        });
        method(symbols::IDirectSoundBuffer_SetCurrentPosition, 2, [](CallFrame& frame, Buffer&, apu::Voice& voice) -> std::uint32_t
        {
            voice.Position = voice.framesOf(frame.GetArgument(1));
            return OK;
        });
        method(symbols::IDirectSoundBuffer_SetVolume, 2, [](CallFrame& frame, Buffer&, apu::Voice& voice) -> std::uint32_t
        {
            voice.Volume = apu::gainOf(static_cast<std::int32_t>(frame.GetArgument(1)));
            return OK;
        });
        method(symbols::IDirectSoundBuffer_SetHeadroom, 2, [](CallFrame& frame, Buffer&, apu::Voice& voice) -> std::uint32_t
        {
            voice.Headroom = apu::gainOf(-static_cast<std::int32_t>(frame.GetArgument(1)));
            return OK;
        });
        method(symbols::IDirectSoundBuffer_SetFrequency, 2, [](CallFrame& frame, Buffer&, apu::Voice& voice) -> std::uint32_t
        {
            voice.Frequency = frame.GetArgument(1);
            return OK;
        });
        method(symbols::IDirectSoundBuffer_SetFilter, 2, [this](CallFrame& frame, Buffer&, apu::Voice& voice) -> std::uint32_t
        {
            setFilter(voice, frame.GetArgument(1));
            return OK;
        });
        method(symbols::IDirectSoundBuffer_SetMixBins, 2, [this](CallFrame& frame, Buffer&, apu::Voice& voice) -> std::uint32_t
        {
            setMixBins(voice, frame.GetArgument(1));
            return OK;
        });
        method(symbols::IDirectSoundBuffer_SetMixBinVolumes, 2, [this](CallFrame& frame, Buffer&, apu::Voice& voice) -> std::uint32_t
        {
            setMixBinVolumes(voice, frame.GetArgument(1));
            return OK;
        });
        method(symbols::IDirectSoundBuffer_SetAllParameters, 3, [](CallFrame& frame, Buffer&, apu::Voice& voice) -> std::uint32_t
        {
            const auto parameters = bjit::guest::Load<layout::Buffer3D>(frame.GetArgument(1));
            std::copy_n(parameters.Position, 3, voice.Position3D);
            voice.MinDistance = parameters.MinDistance;
            voice.MaxDistance = parameters.MaxDistance;
            voice.Mode3D = parameters.Mode;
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
        // The voice keeps its own mix bins; the I3DL2 source's per-voice reverb levels are
        // not reproduced.
        method(symbols::IDirectSoundBuffer_SetOutputBuffer, 2, [](CallFrame&, Buffer&, apu::Voice&) -> std::uint32_t
        {
            return OK;
        });
        method(symbols::IDirectSoundBuffer_SetI3DL2Source, 3, [](CallFrame&, Buffer&, apu::Voice&) -> std::uint32_t
        {
            return OK;
        });
    }
}
