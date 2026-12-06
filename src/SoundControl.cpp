#include "SoundControl.hpp"

#include <brunner/apu/Mixer.hpp>
#include <brunner/platform/AudioOutput.hpp>

#include <bkrnl/Kernel.hpp>

namespace brunner
{
    void SoundControl::setSpeakerMode(SpeakerMode mode)
    {
        const std::uint32_t channels = mode == SpeakerMode::Surround ? apu::SpeakerCount : mode == SpeakerMode::Automatic ? m_Output.deviceChannels()
                                                                                                                          : 2;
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
