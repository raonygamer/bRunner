#pragma once

#include <runner/Export.hpp>

#include <runner/apu/Mixer.hpp>
#include <runner/dsound/DSoundLayout.hpp>

#include <bjit/guest/HostCall.hpp>
#include <bjit/guest/Machine.hpp>
#include <bkrnl/Kernel.hpp>

#include <deque>
#include <span>
#include <unordered_map>
#include <vector>

namespace runner::dsound
{
    // The replacement of the title's DirectSound library. Binds every entry of the library
    // the title reaches to host functions over the APU-style mixer, so that none of the
    // library's own code, which drives the console's audio hardware, runs.
    //
    // Buffers and streams are objects in title memory that name mixer voices. Their state
    // is guarded by the mixer's lock, which the output thread takes as it mixes. Stream
    // callbacks run as the library runs them: on the title's thread, in DirectSoundDoWork,
    // or at once in the call that flushed or released their stream.
    class RUNNER_API DirectSound final : private apu::PacketListener
    {
    public:
        DirectSound(bjit::guest::Machine& recompiler, bkrnl::Kernel& kernel, apu::Mixer& mixer);
        // Stops the title first, so that no title thread is inside a replacement.
        ~DirectSound();
        DirectSound(const DirectSound&) = delete;
        DirectSound& operator=(const DirectSound&) = delete;

    private:
        struct Buffer
        {
            std::uint32_t References = 1;
            // Sample memory the buffer allocated itself, rather than the title's.
            bjit::guest::Address OwnedData = 0;
        };

        struct Stream
        {
            std::uint32_t References = 1;
            std::uint32_t MaxPackets = 1;
            bjit::guest::Address Callback = 0;
            bjit::guest::Address Context = 0;
            // As the title queued them, in step with the voice's packets.
            std::deque<layout::MediaPacket> Packets;
        };

        // A stream callback still to run.
        struct Completion
        {
            bjit::guest::Address Stream;
            bjit::guest::Address Callback;
            bjit::guest::Address Context;
            std::uint32_t PacketContext;
            std::uint32_t Status;
        };

        void bind(bjit::guest::Address address, std::uint32_t argumentCount, bjit::guest::HostFunction function);
        void bindDevice();
        void bindBuffers();
        void bindStreams();

        // Each of these needs the mixer's lock.
        void readFormat(apu::Voice& voice, bjit::guest::Address format);
        void setFilter(apu::Voice& voice, bjit::guest::Address description);
        void setMixBins(apu::Voice& voice, bjit::guest::Address mixBins);
        void setMixBinVolumes(apu::Voice& voice, bjit::guest::Address mixBins);
        void completePacket(bjit::guest::Address id, const Stream& stream, const layout::MediaPacket& packet, std::uint32_t completed, std::uint32_t status, std::vector<Completion>& callbacks);
        // Completes the stream's packets as flushed, and moves its callbacks still to run,
        // in order, to callbacks.
        void flushStream(bjit::guest::Address id, Stream& stream, apu::Voice& voice, std::vector<Completion>& callbacks);
        bjit::guest::Address describeEffectsImage(bjit::guest::Address image, std::uint32_t size);

        void packetPlayed(apu::VoiceID voice) override;
        // Runs callbacks on the calling title thread; the lock must not be held.
        static void runCallbacks(bjit::guest::CallFrame& frame, std::span<const Completion> callbacks);

        bjit::guest::Machine& m_Recompiler;
        bkrnl::Kernel& m_Kernel;
        apu::Mixer& m_Mixer;
        std::vector<bjit::guest::Address> m_Bound;

        bjit::guest::Address m_Device = 0;
        std::unordered_map<bjit::guest::Address, Buffer> m_Buffers;
        std::unordered_map<bjit::guest::Address, Stream> m_Streams;
        std::vector<Completion> m_Completions;
        std::vector<bjit::guest::Address> m_EffectsMemory;
    };
}
