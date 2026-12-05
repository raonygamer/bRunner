#pragma once

#include <brunner/Export.hpp>

#include <atomic>
#include <cstdint>
#include <memory>
#include <span>
#include <thread>
#include <vector>

struct SDL_AudioStream;

namespace brunner::platform
{
    // What an AudioOutput plays: interleaved float frames, in the channel order front left,
    // front right, centre, low frequency, back left, back right, cut to the output's channels.
    class AudioSource
    {
    public:
        // Fills frames, which holds a whole number of frames of channels each. Runs on the
        // output's own thread.
        virtual void render(std::span<float> frames, std::uint32_t channels) = 0;

    protected:
        ~AudioSource() = default;
    };

    // The host's audio output: the default playback device, through SDL3. Where there is no
    // device it renders the source at the same pace and discards it, so that whatever waits
    // on the source still advances.
    class BRUNNER_API AudioOutput
    {
    public:
        static constexpr std::uint32_t Rate = 48000;

        // Starts pulling from source at once; source must outlive the output.
        static std::unique_ptr<AudioOutput> open(AudioSource& source);

        ~AudioOutput();
        AudioOutput(const AudioOutput&) = delete;
        AudioOutput& operator=(const AudioOutput&) = delete;

        // The channels the source fills: 6 or 2. From any thread.
        std::uint32_t channels() const noexcept
        {
            return m_Channels.load(std::memory_order_relaxed);
        }

        // 6 where the device has 5.1 speakers, otherwise 2.
        std::uint32_t deviceChannels() const noexcept
        {
            return m_DeviceChannels;
        }

        // Has the source fill channels, 6 or 2, from its next block on, the system folding
        // them to the device's speakers where it has fewer. From any thread.
        void setChannels(std::uint32_t channels);

        bool audible() const noexcept
        {
            return m_Stream != nullptr;
        }

        // Stops pulling from the source until resumed, so that its voices hold where they
        // are, as while the title does not run to feed them. From any thread.
        void setPaused(bool paused);

    private:
        AudioOutput(AudioSource& source, std::uint32_t channels) noexcept;
        bool openDevice();
        void runSilently(std::stop_token stop);
        void pull(SDL_AudioStream* stream, int bytes);

        AudioSource& m_Source;
        const std::uint32_t m_DeviceChannels;
        std::atomic<std::uint32_t> m_Channels;
        SDL_AudioStream* m_Stream = nullptr;
        std::vector<float> m_Frames;
        std::atomic<bool> m_Paused{ false };
        std::jthread m_SilentThread;
    };
}
