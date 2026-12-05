#pragma once

#include <brunner/Sound.hpp>

namespace brunner
{
    namespace apu
    {
        class Mixer;
    }

    namespace platform
    {
        class AudioOutput;
    }

    // bRunner's Sound: the speakers the mixer mixes for and the output plays.
    class SoundControl final : public Sound
    {
    public:
        // mixer and output must outlive it.
        SoundControl(apu::Mixer& mixer, platform::AudioOutput& output) noexcept :
            m_Mixer(mixer),
            m_Output(output)
        {
        }

        void setSpeakerMode(SpeakerMode mode) override;

    private:
        apu::Mixer& m_Mixer;
        platform::AudioOutput& m_Output;
    };
}
