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
    // Names a voice; the library replacement uses the title object it stands for.
    using VoiceID = std::uint32_t;

    // Hears of the packets stream voices finish, in the order queued, on the output's
    // thread with the mixer's lock held.
    class PacketListener
    {
    public:
        virtual void PacketPlayed(VoiceID voice) = 0;

    protected:
        ~PacketListener() = default;
    };

    // The console's audio processor as BLACK uses it: voices mixed into mix bins, the bins
    // to speakers, and the DSP's I3DL2 reverb on its send. Mixes 5.1 and folds it to stereo
    // for a stereo output, as the console's downmix does.
    //
    // Voices and the mixer's settings change under the lock, which the output's thread takes
    // for each block it mixes; the functions below that take no lock themselves need it held.
    class RUNNER_API Mixer final : public platform::AudioSource
    {
    public:
        Mixer();

        [[nodiscard]] std::unique_lock<std::mutex> Lock()
        {
            return std::unique_lock(mutex);
        }

        void SetPacketListener(PacketListener* observer) noexcept
        {
            packetListener = observer;
        }

        // Whether the output has speakers behind the listener, which 3D voices pan to.
        void SetSurround(bool enabled) noexcept
        {
            surround = enabled;
        }

        bool IsSurround() const noexcept
        {
            return surround;
        }

        // Whether a stereo output plays the same on both speakers.
        void SetMono(bool enabled) noexcept
        {
            mono = enabled;
        }

        bool IsMono() const noexcept
        {
            return mono;
        }

        Voice& AddVoice(VoiceID id);
        void RemoveVoice(VoiceID id);
        Voice* FindVoice(VoiceID id);
        // Starts every voice held for a synchronized start.
        void StartSynchronized();

        Listener3D& GetListener() noexcept
        {
            return listener;
        }

        void SetHeadphones(bool enabled) noexcept
        {
            headphones = enabled;
        }

        // Each step halves what reaches the bin.
        void SetBinHeadroom(std::uint32_t bin, std::uint32_t steps) noexcept;

        void SetReverb(const Reverb::Listener& properties)
        {
            reverb.Set(properties);
        }

        void Render(std::span<float> frames, std::uint32_t channels) override;

    private:
        // A voice's level on one output, or on the reverb send, ramped across the block.
        struct Lane
        {
            std::uint32_t Row;
            std::uint32_t Out;
            float Gain;
            float Step;
        };

        struct Lanes
        {
            Lane Out[GainRows * SpeakerCount];
            std::uint32_t OutCount = 0;
            Lane Send[GainRows];
            std::uint32_t SendCount = 0;
        };

        struct Region
        {
            std::uint32_t Start;
            std::uint32_t End;
        };

        Gains LevelsOf(const Voice& voice, const Placement& placement) const;
        void MixVoice(VoiceID id, Voice& voice, float* out, float* reverbSend, std::uint32_t frames);
        bool StreamFrame(VoiceID id, Voice& voice, float samples[2]);
        bool BufferFrame(Voice& voice, const Region& region, float samples[2]);
        float Sample(Voice& voice, bjit::guest::Address data, std::uint32_t frame, std::uint32_t channel);
        const std::int16_t* DecodedBlock(Voice& voice, std::int64_t block);

        std::mutex mutex;
        std::unordered_map<VoiceID, std::unique_ptr<Voice>> voices;
        PacketListener* packetListener = nullptr;
        Listener3D listener;
        Reverb reverb;
        std::array<std::uint8_t, MixBinCount> binHeadroom{};
        bool surround = false;
        bool mono = false;
        bool headphones = false;
        std::vector<float> mix;
        std::vector<float> send;
    };
}
