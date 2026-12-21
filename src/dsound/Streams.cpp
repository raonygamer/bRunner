#include <runner/dsound/DirectSound.hpp>
#include <runner/dsound/Symbols.hpp>

#include <algorithm>
#include <cstring>

namespace runner::dsound
{
    using bjit::guest::Address;
    using bjit::guest::CallFrame;
    using layout::MediaPacket;

    namespace
    {
        constexpr std::uint32_t OK = 0;                   ///< Successful DirectSound result.
        constexpr std::uint32_t Fail = 0x80004005;        ///< Generic failure returned to the title.
        constexpr std::uint32_t OutOfMemory = 0x8007000E; ///< The kernel could not allocate the requested object.
        /// Status flag indicating room for another packet.
        constexpr std::uint32_t AcceptsInput = 1;
        /// Suspend playback without discarding queued packets.
        constexpr std::uint32_t Pause = 1;
        constexpr std::uint32_t PauseUntilSynchronized = 2; ///< Hold the stream for the next synchronized start.
        /// DSSTREAMFLUSHEX_ASYNC: flush only a stream that is playing.
        constexpr std::uint32_t FlushAsynchronously = 1;

        /// Selects initial attenuation from creation capabilities.
        ///
        /// @param flags Flags from the XDK creation descriptor.
        /// @return Unity for exempt voices, otherwise six decibels of attenuation.
        float HeadroomFor(std::uint32_t flags)
        {
            return flags & layout::Caps::NoDefaultHeadroom ? 1.0f : apu::GainOf(-600);
        }
    }

    void DirectSound::CompletePacket(Address id, const Stream& stream, const MediaPacket& packet, std::uint32_t completed, std::uint32_t status, std::vector<Completion>& callbacks)
    {
        if (packet.CompletedSize)
        {
            bjit::guest::Store(packet.CompletedSize, completed);
        }
        if (packet.Status)
        {
            bjit::guest::Store(packet.Status, status);
        }
        if (stream.Callback)
        {
            callbacks.push_back({ id, stream.Callback, stream.Context, packet.CompletionEventOrContext, status });
        }
        else if (packet.CompletionEventOrContext)
        {
            kernel.SetEvent(packet.CompletionEventOrContext);
        }
    }

    void DirectSound::FlushStream(Address id, Stream& stream, apu::Voice& voice, std::vector<Completion>& callbacks)
    {
        const auto queued = std::ranges::stable_partition(completions, [id](const Completion& completion)
        {
            return completion.Stream != id;
        });
        callbacks.insert(callbacks.end(), queued.begin(), queued.end());
        completions.erase(queued.begin(), queued.end());
        // The packet playing reports what it played.
        std::uint32_t played = voice.BytesOf(static_cast<std::uint32_t>(voice.Position));
        for (const MediaPacket& packet : stream.Packets)
        {
            CompletePacket(id, stream, packet, std::min(played, packet.MaxSize), MediaPacket::StatusFlushed, callbacks);
            played = 0;
        }
        stream.Packets.clear();
        voice.Packets.clear();
        voice.ResetFilters();
        voice.Position = 0;
        voice.Deactivate();
    }

    void DirectSound::PacketPlayed(apu::VoiceID voice)
    {
        const auto found = streams.find(voice);
        if (found == streams.end() || found->second.Packets.empty())
        {
            return;
        }
        Stream& stream = found->second;
        const MediaPacket packet = stream.Packets.front();
        stream.Packets.pop_front();
        CompletePacket(voice, stream, packet, packet.MaxSize, MediaPacket::StatusSuccess, completions);
    }

    void DirectSound::BindStreams()
    {
        Bind(symbols::DirectSoundCreateStream, 2, [this](CallFrame& frame)
        {
            const auto description = bjit::guest::Load<layout::StreamDescription>(frame.GetArgument(0));
            const auto lock = mixer.Lock();
            const Address object = kernel.AllocatePool(layout::Stream::Size);
            if (!object)
            {
                frame.SetResult(OutOfMemory);
                return;
            }
            std::memset(bjit::guest::ToPointer<void>(object), 0, layout::Stream::Size);
            bjit::guest::WriteMarks::Note(object, layout::Stream::Size);
            bjit::guest::Store(object, layout::Stream{ layout::Stream::MediaObjectVtable, layout::Stream::SecondVtable });
            streams[object] = Stream{
                .References = 1,
                .MaxPackets = std::max(description.MaxAttachedPackets, 1u),
                .Callback = description.Callback,
                .Context = description.Context,
                .Packets = {},
            };
            apu::Voice& voice = mixer.AddVoice(object);
            voice.Stream = true;
            ReadFormat(voice, description.Format);
            SetMixBins(voice, description.MixBins);
            voice.Is3D = description.Flags & layout::Caps::Control3D;
            voice.Headroom = HeadroomFor(description.Flags);
            bjit::guest::Store(frame.GetArgument(1), object);
            frame.SetResult(OK);
        });

        // The stream methods: each finds the stream and its voice under the lock, or fails.
        // Callbacks a method flushed run on the calling thread once the lock is let go.
        const auto method = [this](Address address, std::uint32_t arguments, auto function)
        {
            Bind(address, arguments, [this, function](CallFrame& frame)
            {
                std::vector<Completion> flushed;
                std::uint32_t result = Fail;
                {
                    const auto lock = mixer.Lock();
                    const Address object = frame.GetArgument(0);
                    const auto stream = streams.find(object);
                    apu::Voice* const voice = mixer.FindVoice(object);
                    if (stream != streams.end() && voice)
                    {
                        result = function(frame, stream->second, *voice, flushed);
                    }
                }
                RunCallbacks(frame, flushed);
                if (!frame.HasEnded())
                {
                    frame.SetResult(result);
                }
            });
        };

        method(symbols::CDirectSoundStream_AddRef, 1, [](CallFrame&, Stream& stream, apu::Voice&, std::vector<Completion>&) -> std::uint32_t
        {
            return ++stream.References;
        });
        method(symbols::CDirectSoundStream_Release, 1, [this](CallFrame& frame, Stream& stream, apu::Voice& voice, std::vector<Completion>& flushed) -> std::uint32_t
        {
            if (--stream.References > 0)
            {
                return stream.References;
            }
            const Address object = frame.GetArgument(0);
            FlushStream(object, stream, voice, flushed);
            mixer.RemoveVoice(object);
            streams.erase(object);
            kernel.FreePool(object);
            return 0;
        });
        method(symbols::CDirectSoundStream_GetInfo, 2, [](CallFrame& frame, Stream&, apu::Voice& voice, std::vector<Completion>&) -> std::uint32_t
        {
            const apu::SampleFormat& format = voice.Format;
            const std::uint32_t sample = format.Coding == apu::Encoding::XboxADPCM ? apu::ADPCMBlockBytes * format.Channels : format.BlockAlign;
            bjit::guest::Store(frame.GetArgument(1), layout::MediaInfo{ layout::MediaInfo::FixedSampleSize | layout::MediaInfo::FixedPacketAlignment, sample, 0, 0 });
            return OK;
        });
        method(symbols::CDirectSoundStream_GetStatus, 2, [](CallFrame& frame, Stream& stream, apu::Voice&, std::vector<Completion>&) -> std::uint32_t
        {
            bjit::guest::Store(frame.GetArgument(1), stream.Packets.size() < stream.MaxPackets ? AcceptsInput : 0u);
            return OK;
        });
        method(symbols::CDirectSoundStream_Process, 3, [](CallFrame& frame, Stream& stream, apu::Voice& voice, std::vector<Completion>&) -> std::uint32_t
        {
            const Address input = frame.GetArgument(1);
            if (!input)
            {
                return OK;
            }
            const auto packet = bjit::guest::Load<MediaPacket>(input);
            if (packet.CompletedSize)
            {
                bjit::guest::Store<std::uint32_t>(packet.CompletedSize, 0);
            }
            if (packet.Status)
            {
                bjit::guest::Store(packet.Status, MediaPacket::StatusPending);
            }
            if (!voice.Active)
            {
                voice.ResetPlayback();
            }
            stream.Packets.push_back(packet);
            voice.Packets.push_back({ packet.Buffer, packet.MaxSize });
            voice.Active = true;
            voice.Ending = false;
            return OK;
        });
        // Plays out what is queued, then goes quiet.
        method(symbols::CDirectSoundStream_Discontinuity, 1, [this](CallFrame& frame, Stream& stream, apu::Voice& voice, std::vector<Completion>& flushed) -> std::uint32_t
        {
            if (!voice.Packets.empty())
            {
                voice.Ending = true;
            }
            else if (voice.Active)
            {
                FlushStream(frame.GetArgument(0), stream, voice, flushed);
            }
            return OK;
        });
        method(symbols::CDirectSoundStream_Flush, 1, [this](CallFrame& frame, Stream& stream, apu::Voice& voice, std::vector<Completion>& flushed) -> std::uint32_t
        {
            FlushStream(frame.GetArgument(0), stream, voice, flushed);
            return OK;
        });
        method(symbols::CDirectSoundStream_FlushEx, 4, [this](CallFrame& frame, Stream& stream, apu::Voice& voice, std::vector<Completion>& flushed) -> std::uint32_t
        {
            if (frame.GetArgument(3) & FlushAsynchronously && !voice.Active)
            {
                return OK;
            }
            FlushStream(frame.GetArgument(0), stream, voice, flushed);
            return OK;
        });
        method(symbols::CDirectSoundStream_Pause, 2, [](CallFrame& frame, Stream&, apu::Voice& voice, std::vector<Completion>&) -> std::uint32_t
        {
            voice.Paused = frame.GetArgument(1) == Pause;
            voice.Synchronized = frame.GetArgument(1) == PauseUntilSynchronized;
            return OK;
        });
        method(symbols::CDirectSoundStream_SetVolume, 2, [](CallFrame& frame, Stream&, apu::Voice& voice, std::vector<Completion>&) -> std::uint32_t
        {
            voice.Volume = apu::GainOf(static_cast<std::int32_t>(frame.GetArgument(1)));
            return OK;
        });
        method(symbols::CDirectSoundStream_SetHeadroom, 2, [](CallFrame& frame, Stream&, apu::Voice& voice, std::vector<Completion>&) -> std::uint32_t
        {
            voice.Headroom = apu::GainOf(-static_cast<std::int32_t>(frame.GetArgument(1)));
            return OK;
        });
        method(symbols::CDirectSoundStream_SetMixBins, 2, [this](CallFrame& frame, Stream&, apu::Voice& voice, std::vector<Completion>&) -> std::uint32_t
        {
            SetMixBins(voice, frame.GetArgument(1));
            return OK;
        });
        method(symbols::CDirectSoundStream_SetMixBinVolumes, 2, [this](CallFrame& frame, Stream&, apu::Voice& voice, std::vector<Completion>&) -> std::uint32_t
        {
            SetMixBinVolumes(voice, frame.GetArgument(1));
            return OK;
        });
    }
}
