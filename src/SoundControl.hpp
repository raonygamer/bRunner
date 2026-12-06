#pragma once

#include <brunner/Sound.hpp>

namespace bkrnl
{
    class Kernel;
}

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

    // bRunner's Sound: the speakers the mixer mixes for and the output plays, which the
    // console's audio setting reports to the title.
    class SoundControl final : public Sound
    {
    public:
        // mixer, output and kernel must outlive it.
        SoundControl(apu::Mixer& mixer, platform::AudioOutput& output, bkrnl::Kernel& kernel) noexcept :
            m_Mixer(mixer),
            m_Output(output),
            m_Kernel(kernel)
        {
        }

        void setSpeakerMode(SpeakerMode mode) override;

    private:
        apu::Mixer& m_Mixer;
        platform::AudioOutput& m_Output;
        bkrnl::Kernel& m_Kernel;
    };
}
