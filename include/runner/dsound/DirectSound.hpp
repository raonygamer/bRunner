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
    /// One guest mapping that DirectSound accepts in addition to the title's shared buffer.
    struct SampleBank
    {
        /// First guest address above bKRNL's 64 MiB physical window.
        static constexpr bjit::guest::Address Start = 0x84000000;
        /// Exclusive end of the extra 64 MiB reserved for sample banks on demand.
        static constexpr bjit::guest::Address Limit = 0x88000000;

        bjit::guest::Address Data; ///< First byte in title memory.
        std::uint32_t Bytes;       ///< Number of playable bytes, excluding allocation padding.

        /// @param address First sample byte.
        /// @param length Explicit length supplied by SetPlayRegion.
        /// @return Whether the entire nonempty region belongs to this allocation.
        constexpr bool Contains(bjit::guest::Address address, std::uint32_t length) const noexcept
        {
            return address >= Data && length && length <= Bytes && address - Data <= Bytes - length;
        }
    };

    /// The replacement of the title's DirectSound library. Binds every entry of the library the title reaches to
    /// host functions over the APU-style mixer, so that none of the library's own code, which drives the
    /// console's audio hardware, runs.
    ///
    /// Buffers and streams are objects in title memory that name mixer voices. Their state is guarded by the
    /// mixer's lock, which the output thread takes as it mixes. Stream callbacks run as the library runs them: on
    /// the title's thread, in DirectSoundDoWork, or at once in the call that flushed or released their stream.
    class RUNNER_API DirectSound final : private apu::PacketListener
    {
    public:
        /// Registers device, buffer and stream calls and listens for packet completions.
        ///
        /// @param guestMachine Machine executing library calls.
        /// @param guestKernel Kernel providing pool storage and completion events.
        /// @param audioMixer Mixer shared with the audio output thread.
        DirectSound(bjit::guest::Machine& guestMachine, bkrnl::Kernel& guestKernel, apu::Mixer& audioMixer);
        /// Stops the title first, so that no title thread is inside a replacement.
        ~DirectSound();
        /// Keeps the mixer's packet listener and title bindings under one owner.
        DirectSound(const DirectSound&) = delete;
        /// Keeps the mixer's packet listener and title bindings under one owner.
        DirectSound& operator=(const DirectSound&) = delete;

        /// Reserves an additional bank of samples for the lifetime of the device.
        /// Regions can be selected by the same byte offsets the title uses for its own waves.
        ///
        /// @note This mapping does not consume console RAM. Use it only for software playback.
        /// @param bytes Nonzero size of the sample bank.
        /// @return Contiguous title address or zero on allocation failure.
        bjit::guest::Address AllocateSampleBank(std::uint32_t bytes);

    private:
        /// Lifetime of a guest buffer and its optional sample allocation.
        struct Buffer
        {
            std::uint32_t References = 1; ///< Outstanding title references before the object can be released.
            /// Sample memory the buffer allocated itself, rather than the title's.
            bjit::guest::Address OwnedData = 0;
        };

        /// Title-side queue paired with a mixer voice.
        struct Stream
        {
            std::uint32_t References = 1;      ///< Outstanding title references before the object can be released.
            std::uint32_t MaxPackets = 1;      ///< Backpressure threshold for accepting new packets.
            bjit::guest::Address Callback = 0; ///< Guest routine to notify on completion, zero for event delivery.
            bjit::guest::Address Context = 0;  ///< Opaque word supplied when the stream was created.
            /// As the title queued them, in step with the voice's packets.
            std::deque<layout::MediaPacket> Packets;
        };

        /// A stream callback still to run.
        struct Completion
        {
            bjit::guest::Address Stream;   ///< Guest stream used to collect deferred callbacks during a flush.
            bjit::guest::Address Callback; ///< Guest function to invoke outside the mixer lock.
            bjit::guest::Address Context;  ///< Stream context passed as the first callback argument.
            std::uint32_t PacketContext;   ///< Per-submission value from the media packet.
            std::uint32_t Status;          ///< Completion code to deliver to the title.
        };

        /// Replaces an XDK stdcall entry and records it for removal at shutdown.
        ///
        /// @param address Entry point in the running release.
        /// @param argumentCount Stack arguments popped on return.
        /// @param function Host implementation called on the title thread.
        void Bind(bjit::guest::Address address, std::uint32_t argumentCount, bjit::guest::HostFunction function);
        /// Installs device creation, listener, DSP and deferred work calls.
        void BindDevice();
        /// Installs sample storage, play region and buffer control calls.
        void BindBuffers();
        /// Installs stream submission, flow control and completion calls.
        void BindStreams();

        /// Configures the voice from the guest wave format.
        ///
        /// @note Caller holds the mixer lock.
        /// @param voice Mixer voice associated with the guest object.
        /// @param format Guest address of the wave descriptor.
        void ReadFormat(apu::Voice& voice, bjit::guest::Address format);
        /// Applies the guest filter coefficients to the voice.
        ///
        /// @note Caller holds the mixer lock.
        /// @param voice Mixer voice associated with the guest object.
        /// @param description Guest address of the filter settings.
        void SetFilter(apu::Voice& voice, bjit::guest::Address description);
        /// Replaces the destinations and gains of a voice.
        ///
        /// @note Caller holds the mixer lock.
        /// @param voice Mixer voice associated with the guest object.
        /// @param mixBins Guest list of destination and level pairs.
        void SetMixBins(apu::Voice& voice, bjit::guest::Address mixBins);
        /// Changes gains without rebuilding the routing list.
        ///
        /// @note Caller holds the mixer lock.
        /// @param voice Mixer voice associated with the guest object.
        /// @param mixBins Guest list of destination and level pairs.
        void SetMixBinVolumes(apu::Voice& voice, bjit::guest::Address mixBins);
        /// Writes completion fields and signals an event or queues a callback.
        ///
        /// @note Caller holds the mixer lock. Guest callbacks run only after releasing it.
        /// @param id Guest address identifying the stream.
        /// @param stream Title-side stream state paired with the voice.
        /// @param packet Submission containing the completion destinations.
        /// @param completed Number of bytes consumed.
        /// @param status Result to publish to the title.
        /// @param callbacks Destination for deferred guest calls.
        void CompletePacket(bjit::guest::Address id, const Stream& stream, const layout::MediaPacket& packet, std::uint32_t completed, std::uint32_t status, std::vector<Completion>& callbacks);
        /// Delivers pending completions in order and aborts outstanding packets, preserving bytes already played.
        ///
        /// @note Caller holds the mixer lock.
        /// @param id Guest address identifying the stream.
        /// @param stream Title-side stream state paired with the voice.
        /// @param voice Mixer voice associated with the guest object.
        /// @param callbacks Destination for deferred guest calls.
        void FlushStream(bjit::guest::Address id, Stream& stream, apu::Voice& voice, std::vector<Completion>& callbacks);
        /// Builds title-visible mappings for the loaded DSP effects.
        ///
        /// @param image Address of the downloaded image.
        /// @param size Available image bytes.
        /// @return Guest address of the description or zero on allocation failure.
        bjit::guest::Address DescribeEffectsImage(bjit::guest::Address image, std::uint32_t size);

        /// Retires the oldest packet as the mixer consumes it.
        ///
        /// @note Runs on the audio thread with the mixer locked. Defers any title callback.
        /// @param voice ID of the stream voice whose packet just finished.
        void PacketPlayed(apu::VoiceID voice) override;
        /// Invokes pending completions on the calling title thread.
        ///
        /// @note Release the mixer lock before entering guest code.
        /// @param frame Current guest call used to invoke the stream's handler.
        /// @param callbacks Completions in delivery order.
        static void RunCallbacks(bjit::guest::CallFrame& frame, std::span<const Completion> callbacks);

        bjit::guest::Machine& machine;           ///< Installs and removes the title's library bindings.
        bkrnl::Kernel& kernel;                   ///< Provides title object storage and completion events.
        apu::Mixer& mixer;                       ///< Owns playback voices and the lock protecting their associated title objects.
        std::vector<bjit::guest::Address> bound; ///< Guest entry points to unbind after the title stops.

        bjit::guest::Address device = 0; ///< Guest handle of the shared DirectSound device, zero until created.
        /// Sample ownership and reference counts indexed by guest address.
        std::unordered_map<bjit::guest::Address, Buffer> buffers;
        /// Packet queues indexed by the guest object's voice ID.
        std::unordered_map<bjit::guest::Address, Stream> streams;
        std::vector<Completion> completions; ///< Played packets waiting for a title thread to invoke their callbacks.
        /// Guest allocations retained for DSP descriptions and segments.
        std::vector<bjit::guest::Address> effectsMemory;
        std::vector<SampleBank> sampleBanks; ///< Extra sample storage, guarded by the mixer lock.
    };
}
