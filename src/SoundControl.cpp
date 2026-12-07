#include "SoundControl.hpp"

#include <runner/apu/Mixer.hpp>
#include <runner/platform/AudioOutput.hpp>

#include <bkrnl/Kernel.hpp>

namespace runner
{
    void SoundControl::setSpeakerMode(SpeakerMode mode)
    {
        std::uint32_t channels = 2;
        if (mode == SpeakerMode::Surround)
        {
            channels = apu::SpeakerCount;
        }
        else if (mode == SpeakerMode::Automatic)
        {
            channels = m_Output.deviceChannels();
        }
        m_Output.setChannels(channels);
        const bool surround = m_Output.channels() >= apu::SpeakerCount;
        const bool mono = mode == SpeakerMode::Mono;
        {
            const auto lock = m_Mixer.lock();
            m_Mixer.setSurround(surround);
            m_Mixer.setMono(mono);
        }
        // Titles choose how they mix from it, most as they start, before the title runs.
        m_Kernel.setSpeakers(surround ? bkrnl::SpeakerLayout::Surround : mono ? bkrnl::SpeakerLayout::Mono
                                                                              : bkrnl::SpeakerLayout::Stereo);
    }
}
