#include "SoundControl.hpp"

#include <brunner/apu/Mixer.hpp>
#include <brunner/platform/AudioOutput.hpp>

namespace brunner
{
    void SoundControl::setSpeakerMode(SpeakerMode mode)
    {
        const std::uint32_t channels = mode == SpeakerMode::Surround ? apu::SpeakerCount : mode == SpeakerMode::Automatic ? m_Output.deviceChannels()
                                                                                                                          : 2;
        m_Output.setChannels(channels);
        const auto lock = m_Mixer.lock();
        m_Mixer.setSurround(m_Output.channels() >= apu::SpeakerCount);
        m_Mixer.setMono(mode == SpeakerMode::Mono);
    }
}
