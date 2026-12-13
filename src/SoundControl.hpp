#pragma once

#include <runner/Sound.hpp>

namespace bkrnl
{
    class Kernel;
}

namespace runner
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
        // audioMixer, audioOutput and guestKernel must outlive it.
        SoundControl(apu::Mixer& audioMixer, platform::AudioOutput& audioOutput, bkrnl::Kernel& guestKernel) noexcept :
            mixer(audioMixer),
            output(audioOutput),
            kernel(guestKernel)
        {
        }

        void SetSpeakerMode(SpeakerMode mode) override;

    private:
        apu::Mixer& mixer;
        platform::AudioOutput& output;
        bkrnl::Kernel& kernel;
    };
}
