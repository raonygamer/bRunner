#include <runner/platform/AudioOutput.hpp>

#include "platform/SDLSession.hpp"
#include <runner/Log.hpp>
#include <runner/platform/ThreadName.hpp>

#include <SDL3/SDL.h>

#include <chrono>

namespace runner::platform
{
    namespace
    {
        constexpr std::uint32_t StereoChannels = 2;   ///< The channels of a stereo mix.
        constexpr std::uint32_t SurroundChannels = 6; ///< The channels of a 5.1 mix.
        /// The frames the output renders at a time, about 10 ms: low latency for the title's
        /// sound without waking too often.
        constexpr std::uint32_t BlockFrames = 480;
    }

    std::unique_ptr<AudioOutput> AudioOutput::Open(AudioSource& source)
    {
        std::uint32_t channels = StereoChannels;
        const bool initialized = SDL_InitSubSystem(SDL_INIT_AUDIO);
        if (initialized)
        {
            SDL_AudioSpec spec{};
            if (SDL_GetAudioDeviceFormat(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr) && spec.channels >= static_cast<int>(SurroundChannels))
            {
                channels = SurroundChannels;
            }
        }
        std::unique_ptr<AudioOutput> output(new AudioOutput(source, channels));
        if (initialized && output->OpenDevice())
        {
            LogLine("audio: {}, driver {}", channels == SurroundChannels ? "5.1" : "stereo", SDL_GetCurrentAudioDriver());
            return output;
        }
        LogLine("audio: no output device{}{}, mixing silently", initialized ? ": " : "", initialized ? SDL_GetError() : "");
        if (initialized)
        {
            QuitSubsystem(SDL_INIT_AUDIO);
        }
        output->frames.resize(std::size_t(BlockFrames) * SurroundChannels);
        output->silentThread = std::jthread([output = output.get()](std::stop_token stop)
        {
            NameThisThread("Audio Thread");
            output->RunSilently(stop);
        });
        return output;
    }

    AudioOutput::AudioOutput(AudioSource& audioSource, std::uint32_t channelCount) noexcept :
        source(audioSource),
        deviceChannels(channelCount),
        channels(channelCount)
    {
    }

    AudioOutput::~AudioOutput()
    {
        if (stream)
        {
            SDL_DestroyAudioStream(stream);
            QuitSubsystem(SDL_INIT_AUDIO);
        }
        // The silent thread stops as the jthread goes.
    }

    bool AudioOutput::OpenDevice()
    {
        SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, "480");
        const SDL_AudioSpec spec{ SDL_AUDIO_F32, static_cast<int>(GetChannels()), static_cast<int>(Rate) };
        // Room for a large device block at the most channels, so that the callback does not
        // allocate.
        frames.resize(std::size_t(BlockFrames) * 8 * SurroundChannels);
        stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, [](void* output, SDL_AudioStream* deviceStream, int additional, int)
        {
            static_cast<AudioOutput*>(output)->Pull(deviceStream, additional);
        }, this);
        if (!stream)
        {
            return false;
        }
        if (!SDL_ResumeAudioStreamDevice(stream))
        {
            SDL_DestroyAudioStream(stream);
            stream = nullptr;
            return false;
        }
        return true;
    }

    void AudioOutput::Pull(SDL_AudioStream* deviceStream, int bytes)
    {
        // SDL holds the stream's lock through the callback, which SetChannels takes.
        const std::uint32_t channelCount = this->GetChannels();
        const std::size_t frameBytes = sizeof(float) * channelCount;
        std::size_t remaining = (static_cast<std::size_t>(bytes) + frameBytes - 1) / frameBytes;
        while (remaining > 0)
        {
            const std::size_t block = std::min(remaining, frames.size() / channelCount);
            const std::span<float> samples(frames.data(), block * channelCount);
            source.Render(samples, channelCount);
            SDL_PutAudioStreamData(deviceStream, samples.data(), static_cast<int>(samples.size_bytes()));
            remaining -= block;
        }
    }

    void AudioOutput::SetChannels(std::uint32_t channelCount)
    {
        channelCount = channelCount >= SurroundChannels ? SurroundChannels : StereoChannels;
        if (!stream)
        {
            channels = channelCount;
            return;
        }
        SDL_LockAudioStream(stream);
        if (channelCount != channels)
        {
            const SDL_AudioSpec spec{ SDL_AUDIO_F32, static_cast<int>(channelCount), static_cast<int>(Rate) };
            if (SDL_SetAudioStreamFormat(stream, &spec, nullptr))
            {
                channels = channelCount;
                LogLine("audio: mix {}", channelCount == SurroundChannels ? "5.1" : "stereo");
            }
        }
        SDL_UnlockAudioStream(stream);
    }

    void AudioOutput::SetPaused(bool enabled)
    {
        if (paused.exchange(enabled) == enabled)
        {
            return;
        }
        if (stream)
        {
            // The device stops asking, rather than playing what the source no longer feeds.
            if (enabled)
            {
                SDL_PauseAudioStreamDevice(stream);
            }
            else
            {
                SDL_ResumeAudioStreamDevice(stream);
            }
        }
    }

    void AudioOutput::RunSilently(std::stop_token stop)
    {
        using Clock = std::chrono::steady_clock;
        const auto block = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(double(BlockFrames) / Rate));
        auto next = Clock::now();
        while (!stop.stop_requested())
        {
            if (!paused.load(std::memory_order_relaxed))
            {
                const std::uint32_t channelCount = this->GetChannels();
                source.Render(std::span(frames.data(), std::size_t(BlockFrames) * channelCount), channelCount);
            }
            next += block;
            std::this_thread::sleep_until(next);
        }
    }
}
