#include <brunner/platform/AudioOutput.hpp>

#include "Log.hpp"
#include "platform/SDLSession.hpp"
#include <brunner/platform/ThreadName.hpp>

#include <SDL3/SDL.h>

#include <chrono>

namespace brunner::platform
{
    namespace
    {
        constexpr std::uint32_t StereoChannels = 2;
        constexpr std::uint32_t SurroundChannels = 6;
        // About 10 ms a block: low latency for the title's sound without waking too often.
        constexpr std::uint32_t BlockFrames = 480;
    }

    std::unique_ptr<AudioOutput> AudioOutput::open(AudioSource& source)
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
        if (initialized && output->openDevice())
        {
            logLine("audio: {} on {}", channels == SurroundChannels ? "5.1" : "stereo", SDL_GetCurrentAudioDriver());
            return output;
        }
        logLine("audio: no output device{}{}; playing silently", initialized ? ": " : "", initialized ? SDL_GetError() : "");
        if (initialized)
        {
            quitSubsystem(SDL_INIT_AUDIO);
        }
        output->m_Frames.resize(std::size_t(BlockFrames) * SurroundChannels);
        output->m_SilentThread = std::jthread([output = output.get()](std::stop_token stop)
        {
            nameThisThread("Audio Thread");
            output->runSilently(stop);
        });
        return output;
    }

    AudioOutput::AudioOutput(AudioSource& source, std::uint32_t channels) noexcept :
        m_Source(source),
        m_DeviceChannels(channels),
        m_Channels(channels)
    {
    }

    AudioOutput::~AudioOutput()
    {
        if (m_Stream)
        {
            SDL_DestroyAudioStream(m_Stream);
            quitSubsystem(SDL_INIT_AUDIO);
        }
        // The silent thread stops as the jthread goes.
    }

    bool AudioOutput::openDevice()
    {
        SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, "480");
        const SDL_AudioSpec spec{ SDL_AUDIO_F32, static_cast<int>(channels()), static_cast<int>(Rate) };
        // Room for a large device block at the most channels, so that the callback does not
        // allocate.
        m_Frames.resize(std::size_t(BlockFrames) * 8 * SurroundChannels);
        m_Stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, [](void* output, SDL_AudioStream* stream, int additional, int)
        {
            static_cast<AudioOutput*>(output)->pull(stream, additional);
        }, this);
        if (!m_Stream)
        {
            return false;
        }
        if (!SDL_ResumeAudioStreamDevice(m_Stream))
        {
            SDL_DestroyAudioStream(m_Stream);
            m_Stream = nullptr;
            return false;
        }
        return true;
    }

    void AudioOutput::pull(SDL_AudioStream* stream, int bytes)
    {
        // SDL holds the stream's lock through the callback, which setChannels takes.
        const std::uint32_t channels = this->channels();
        const std::size_t frameBytes = sizeof(float) * channels;
        std::size_t frames = (static_cast<std::size_t>(bytes) + frameBytes - 1) / frameBytes;
        while (frames > 0)
        {
            const std::size_t block = std::min(frames, m_Frames.size() / channels);
            const std::span<float> samples(m_Frames.data(), block * channels);
            m_Source.render(samples, channels);
            SDL_PutAudioStreamData(stream, samples.data(), static_cast<int>(samples.size_bytes()));
            frames -= block;
        }
    }

    void AudioOutput::setChannels(std::uint32_t channels)
    {
        channels = channels >= SurroundChannels ? SurroundChannels : StereoChannels;
        if (!m_Stream)
        {
            m_Channels = channels;
            return;
        }
        SDL_LockAudioStream(m_Stream);
        if (channels != m_Channels)
        {
            const SDL_AudioSpec spec{ SDL_AUDIO_F32, static_cast<int>(channels), static_cast<int>(Rate) };
            if (SDL_SetAudioStreamFormat(m_Stream, &spec, nullptr))
            {
                m_Channels = channels;
                logLine("audio: mixing for {}", channels == SurroundChannels ? "5.1" : "stereo");
            }
        }
        SDL_UnlockAudioStream(m_Stream);
    }

    void AudioOutput::setPaused(bool paused)
    {
        if (m_Paused.exchange(paused) == paused)
        {
            return;
        }
        if (m_Stream)
        {
            // The device stops asking, rather than playing what the source no longer feeds.
            if (paused)
            {
                SDL_PauseAudioStreamDevice(m_Stream);
            }
            else
            {
                SDL_ResumeAudioStreamDevice(m_Stream);
            }
        }
    }

    void AudioOutput::runSilently(std::stop_token stop)
    {
        using Clock = std::chrono::steady_clock;
        const auto block = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(double(BlockFrames) / Rate));
        auto next = Clock::now();
        while (!stop.stop_requested())
        {
            if (!m_Paused.load(std::memory_order_relaxed))
            {
                const std::uint32_t channels = this->channels();
                m_Source.render(std::span(m_Frames.data(), std::size_t(BlockFrames) * channels), channels);
            }
            next += block;
            std::this_thread::sleep_until(next);
        }
    }
}
