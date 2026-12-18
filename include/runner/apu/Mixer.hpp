#pragma once

#include <runner/Export.hpp>

#include <runner/apu/Placement.hpp>
#include <runner/apu/Reverb.hpp>
#include <runner/apu/Voice.hpp>
#include <runner/platform/AudioOutput.hpp>

#include <array>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace runner::apu
{
    /// Names a voice; the library replacement uses the title object it stands for.
    using VoiceID = std::uint32_t;

    /// Hears of the packets stream voices finish, in the order queued, on the output's thread with the mixer's
    /// lock held.
    class PacketListener
    {
    public:
        /// Reports that a stream consumed its oldest submission.
        ///
        /// @note Runs under the mixer lock on the audio thread. Defer title callbacks.
        /// @param voice ID of the stream being mixed.
        virtual void PacketPlayed(VoiceID voice) = 0;

    protected:
        /// Leaves observer lifetime with its owner.
        ~PacketListener() = default;
    };

    /// Optional source of replacement samples before the voice filter and spatial routing.
    class VoiceSource
    {
    public:
        /// Provides interleaved mono or stereo output at the mixer rate, starting at the current cursor.
        ///
        /// @param id Title voice identifier.
        /// @param voice Read-only state, including guest sample storage and play regions.
        /// @param step Source frames per output frame including pitch and frequency changes.
        /// @param frames Maximum output frame count for this block.
        /// @return Samples valid until the next call, or empty for native playback. A partial block
        /// falls back to title samples once exhausted. The mixer still advances the original cursor.
        /// @note Runs under the mixer lock on the audio thread. Never block, allocate or perform I/O.
        virtual std::span<const float> RenderVoice(VoiceID id, const Voice& voice, double step, std::uint32_t frames) noexcept = 0;

    protected:
        /// Lifetime belongs to the provider.
        ~VoiceSource() = default;
    };

    /// The console's audio processor as BLACK uses it: voices mixed into mix bins, the bins to speakers, and the
    /// DSP's I3DL2 reverb on its send. Mixes 5.1 and folds it to stereo for a stereo output, as the console's
    /// downmix does.
    ///
    /// Voices and the mixer's settings change under the lock, which the output's thread takes for each block it
    /// mixes; the functions below that take no lock themselves need it held.
    class RUNNER_API Mixer final : public platform::AudioSource
    {
    public:
        /// Initializes speaker routing and effect state before playback.
        Mixer();

        /// Acquires exclusive access to voices, listener and routing settings.
        ///
        /// @return A guard that releases the mixer when destroyed.
        [[nodiscard]] std::unique_lock<std::mutex> Lock()
        {
            return std::unique_lock(mutex);
        }

        /// Exchanges the optional provider under the mixer lock, draining any active callback.
        ///
        /// @param expected Current provider, or null to claim an unused slot.
        /// @param replacement Borrowed provider, or null to detach before destruction.
        /// @return True if the expected provider was installed.
        bool SetVoiceSource(VoiceSource* expected, VoiceSource* replacement);

        /// Changes who receives packet completions.
        ///
        /// @param observer Borrowed listener or null to stop notifications.
        void SetPacketListener(PacketListener* observer) noexcept
        {
            packetListener = observer;
        }

        /// Enables or disables rear speaker panning.
        ///
        /// @param enabled True for output with speakers behind the listener.
        void SetSurround(bool enabled) noexcept
        {
            surround = enabled;
        }

        /// Checks current spatial routing.
        ///
        /// @return True when voices can pan to rear speakers.
        bool IsSurround() const noexcept
        {
            return surround;
        }

        /// Selects the downmix for two-channel devices.
        ///
        /// @param enabled True to duplicate a mono mix on both channels.
        void SetMono(bool enabled) noexcept
        {
            mono = enabled;
        }

        /// Checks the stereo downmix policy.
        ///
        /// @return True when the two outputs carry the same sample.
        bool IsMono() const noexcept
        {
            return mono;
        }

        /// Installs fresh state for a title object, replacing any previous voice.
        ///
        /// @param id Title object identifying the voice.
        /// @return New voice, valid until removed or replaced.
        Voice& AddVoice(VoiceID id);
        /// Releases a voice and its queued packet references.
        ///
        /// @param id Title object identifying the voice.
        void RemoveVoice(VoiceID id);
        /// Looks up playback state without creating a voice.
        ///
        /// @param id Title object identifying the voice.
        /// @return Borrowed voice or null for an unknown ID.
        Voice* FindVoice(VoiceID id);
        /// Sets what a voice loses on its way to the listener beyond what the title set, until it is set again or
        /// the voice is replaced. Levels above 0 are taken as 0.
        ///
        /// This is how a mod models propagation the console did not, such as the air's absorption of high
        /// frequencies over distance, for any voice, whether the title places it in 3D or pans it itself: the mod
        /// works out the loss from what it knows of the voice and sets it as often as that changes. The level
        /// ramps across the next mixed block; the high-frequency filter changes at its start.
        ///
        /// @param id Title object identifying the voice: a buffer's or stream's interface pointer.
        /// @param loss Level and high-frequency level to take from all of the voice's output.
        /// @return False when no voice has that ID.
        /// @note Needs the mixer's lock, as the voices' other settings do.
        bool SetPathLoss(VoiceID id, const PathLoss& loss) noexcept;
        /// Starts every voice held for a synchronized start.
        void StartSynchronized();

        /// Provides the reference frame for spatial mixing.
        ///
        /// @return Mutable listener state to use under the mixer lock.
        Listener3D& GetListener() noexcept
        {
            return listener;
        }

        /// Selects headphone placement for spatial voices.
        ///
        /// @param enabled True to route rear sources through the front pair.
        void SetHeadphones(bool enabled) noexcept
        {
            headphones = enabled;
        }

        /// Attenuates a destination bus before it reaches a speaker or effect.
        ///
        /// @param bin Mix bin index.
        /// @param steps Number of halvings applied to its amplitude.
        void SetBinHeadroom(std::uint32_t bin, std::uint32_t steps) noexcept;

        /// Schedules a change to the room response.
        ///
        /// @param properties Listener environment copied into the reverb processor.
        void SetReverb(const Reverb::Listener& properties)
        {
            reverb.Set(properties);
        }

        /// Mixes active voices, applies room effects and converts to the output layout.
        ///
        /// @param frames Interleaved samples to fill.
        /// @param channels Output channel count.
        /// @note Called by one output thread. Acquires the mixer lock internally.
        void Render(std::span<float> frames, std::uint32_t channels) override;

    private:
        /// A voice's level on one output, or on the reverb send, ramped across the block.
        struct Lane
        {
            std::uint32_t Row; ///< Input channel or ear whose samples feed the lane.
            std::uint32_t Out; ///< Speaker index for a dry lane.
            float Gain;        ///< Linear amplitude at the current output frame.
            float Step;        ///< Increment applied between successive frames.
        };

        /// Active gain ramps for one block of a voice.
        struct Lanes
        {
            Lane Out[GainRows * SpeakerCount]; ///< Routes to speakers with a nonzero contribution during the block.
            std::uint32_t OutCount = 0;        ///< Number of active speaker routes.
            Lane Send[GainRows];               ///< Routes to the shared mono reverb bus.
            std::uint32_t SendCount = 0;       ///< Number of active effect routes.
        };

        /// Frame interval bounding buffer interpolation and wrapping.
        struct Region
        {
            std::uint32_t Start; ///< Frame to resume at after a loop.
            std::uint32_t End;   ///< Exclusive source frame boundary.
        };

        /// Resolves routing and headroom at the current spatial position.
        ///
        /// @param voice Playback state accessed under the mixer lock.
        /// @param placement Distance and panning coefficients for this block.
        /// @return Endpoint gains for the next mixing ramp.
        Gains LevelsOf(const Voice& voice, const Placement& placement) const;
        /// Adds one voice to the dry mix and room send, advancing its cursor.
        ///
        /// @param id Title object identifying the voice.
        /// @param voice Playback state accessed under the mixer lock.
        /// @param out Interleaved 5.1 accumulation buffer.
        /// @param reverbSend Mono effect accumulation buffer.
        /// @param frames Number of output frames.
        void MixVoice(VoiceID id, Voice& voice, float* out, float* reverbSend, std::uint32_t frames);
        /// Interpolates across queued packet boundaries and retires exhausted packets.
        ///
        /// @param id Title object identifying the voice.
        /// @param voice Playback state accessed under the mixer lock.
        /// @param samples Destination for a mono or stereo sample.
        /// @param replacement Optional provider data for this output frame.
        /// @return False when no packet can supply a frame.
        bool StreamFrame(VoiceID id, Voice& voice, float samples[2], const float* replacement);
        /// Interpolates a resident sample and handles the end of its region.
        ///
        /// @param voice Playback state accessed under the mixer lock.
        /// @param region Play or loop interval in source frames.
        /// @param samples Destination for a mono or stereo sample.
        /// @param replacement Optional provider data for this output frame.
        /// @return False after playback stops or without sample data.
        bool BufferFrame(Voice& voice, const Region& region, float samples[2], const float* replacement);
        /// Reads and normalizes one source component, decoding compressed blocks on demand.
        ///
        /// @param voice Playback state accessed under the mixer lock.
        /// @param data Guest start address of the source data.
        /// @param frame Zero-based source frame.
        /// @param channel Channel index clamped to the last available channel.
        /// @return Signed floating point amplitude.
        float Sample(Voice& voice, bjit::guest::Address data, std::uint32_t frame, std::uint32_t channel);
        /// Reuses or decodes a block in the voice's two-slot cache.
        ///
        /// @param voice Playback state accessed under the mixer lock.
        /// @param block Guest address of the compressed block.
        /// @return Borrowed interleaved PCM valid until its slot is reused.
        const std::int16_t* DecodedBlock(Voice& voice, std::int64_t block);

        std::mutex mutex;                                           ///< Protects voice lifetime, spatial state, packet queues and routing.
        std::unordered_map<VoiceID, std::unique_ptr<Voice>> voices; ///< Playback state keyed by title object identity.
        PacketListener* packetListener = nullptr;                   ///< Borrowed consumer of completion notifications.
        Listener3D listener;                                        ///< Reference pose for positioning spatial voices.
        Reverb reverb;                                              ///< Room response shared across all voices.
        std::array<std::uint8_t, MixBinCount> binHeadroom{};        ///< Number of attenuation steps per mix bin.
        bool surround = false;                                      ///< Whether to distribute power to rear speakers.
        bool mono = false;                                          ///< Whether to duplicate a single channel on stereo output.
        bool headphones = false;                                    ///< Whether to suppress rear crosstalk panning.
        std::vector<float> mix;                                     ///< Reusable six-channel scratch space for one output block.
        std::vector<float> send;                                    ///< Summed mono effect input for each output frame.
        VoiceSource* source = nullptr;                              ///< Borrowed only under the mixer lock.
    };
}
