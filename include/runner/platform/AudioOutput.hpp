#pragma once

#include <runner/Export.hpp>

#include <atomic>
#include <cstdint>
#include <memory>
#include <span>
#include <thread>
#include <vector>

struct SDL_AudioStream;

namespace runner::platform
{
    /// What an AudioOutput plays: interleaved float frames, in the channel order front left,
    /// front right, centre, low frequency, back left, back right, cut to the output's channels.
    class AudioSource
    {
    public:
        /// Fills @p frames with the next frames to play.
        ///
        /// @param frames The samples to fill: a whole number of frames of @p channels each.
        /// @param channels The channels in each frame, 6 or 2.
        /// @note Runs on the output's own thread.
        virtual void Render(std::span<float> frames, std::uint32_t channels) = 0;

    protected:
        /// Does not destroy the source through this interface; its owner does.
        ~AudioSource() = default;
    };

    /// The host's audio output: the default playback device, through SDL3. Where there is no
    /// device it renders the source at the same pace and discards it, so that whatever waits
    /// on the source still advances.
    class RUNNER_API AudioOutput
    {
    public:
        static constexpr std::uint32_t Rate = 48000; ///< The frames a second the source fills.

        /// Opens the default playback device, with 5.1 channels where it has them, and starts
        /// pulling from @p source at once.
        ///
        /// @param source What the output plays.
        /// @return The output; never null. Where no device opens, one that renders @p source
        /// silently on a thread of its own at the device's pace.
        /// @note @p source must outlive the output.
        static std::unique_ptr<AudioOutput> Open(AudioSource& source);

        /// Closes the device, or stops the silent thread, and with it the pulls from the source.
        ~AudioOutput();
        /// Prevents two outputs from owning the same device stream and worker.
        AudioOutput(const AudioOutput&) = delete;
        /// Prevents replacement while the device may still be pulling samples.
        AudioOutput& operator=(const AudioOutput&) = delete;

        /// The channels the source fills.
        ///
        /// @return 6 or 2.
        /// @note From any thread.
        std::uint32_t GetChannels() const noexcept
        {
            return channels.load(std::memory_order_relaxed);
        }

        /// The channels the device has.
        ///
        /// @return 6 where the device has 5.1 speakers, otherwise 2.
        std::uint32_t GetDeviceChannels() const noexcept
        {
            return deviceChannels;
        }

        /// Has the source fill @p channelCount channels from its next block on, the system
        /// folding them to the device's speakers where it has fewer.
        ///
        /// @param channelCount 6 or more for 5.1, anything less for stereo. Where the stream
        /// refuses the new format, the channels stay as they were.
        /// @note From any thread.
        void SetChannels(std::uint32_t channelCount);

        /// Whether a device plays what the source renders.
        ///
        /// @return False where the output renders silently for want of a device.
        bool IsAudible() const noexcept
        {
            return stream != nullptr;
        }

        /// Stops pulling from the source until resumed, so that its voices hold where they
        /// are, as while the title does not run to feed them.
        ///
        /// @param enabled True to pause, false to resume.
        /// @note From any thread.
        void SetPaused(bool enabled);

    private:
        /// Makes an output that has yet to open a device or start its silent thread.
        ///
        /// @param audioSource What the output plays.
        /// @param channelCount The device's channels, which the source fills at first: 6 or 2.
        AudioOutput(AudioSource& audioSource, std::uint32_t channelCount) noexcept;

        /// Opens a stream on the default playback device in the output's channels and starts
        /// it.
        ///
        /// @return Whether the stream opened and started; where it did not, there is no stream.
        bool OpenDevice();

        /// Renders the source a block at a time at the device's pace and discards it, until
        /// @p stop is asked for; the body of the silent thread.
        ///
        /// @param stop Ends the loop.
        void RunSilently(std::stop_token stop);

        /// Renders at least @p bytes of the source into @p deviceStream; SDL's callback for
        /// more data.
        ///
        /// @param deviceStream The stream SDL asks to feed.
        /// @param bytes The bytes SDL needs, rounded up to whole frames.
        /// @note Runs on SDL's audio thread, holding the stream's lock.
        void Pull(SDL_AudioStream* deviceStream, int bytes);

        AudioSource& source;                 ///< What the output plays.
        const std::uint32_t deviceChannels;  ///< The device's channels, 6 or 2.
        std::atomic<std::uint32_t> channels; ///< The channels the source fills, 6 or 2.
        SDL_AudioStream* stream = nullptr;   ///< The device's stream, or null where it renders silently.
        std::vector<float> frames;           ///< The buffer the source renders into, sized once so that no pull allocates.
        std::atomic<bool> paused{ false };   ///< Whether the output has stopped pulling from the source.
        std::jthread silentThread;           ///< Renders the source where there is no device; not started otherwise.
    };
}
