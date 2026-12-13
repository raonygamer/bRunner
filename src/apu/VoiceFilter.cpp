#include <runner/apu/VoiceFilter.hpp>

#include <algorithm>
#include <cmath>

namespace runner::apu
{
    // Only the low word of each coefficient reaches the register.
    void VoiceFilter::Channel::Configure(std::uint32_t cutoff, std::uint32_t resonance) noexcept
    {
        const float octaves = float(static_cast<std::int16_t>(cutoff & 0xFFFF)) / 4096.0f;
        Frequency = std::clamp(std::exp2(octaves), 1.0f / 256, 1.0f);
        Damping = std::clamp(float(resonance & 0xFFFF) / 32768.0f, 0.079407f, 1.0f);
    }

    float VoiceFilter::Channel::Run(float input) noexcept
    {
        const float high = input - Low - Damping * Band;
        Band += Frequency * high;
        Low += Frequency * Band;
        // No denormals on silent voices.
        if (std::fabs(Low) < 1e-20f)
        {
            Low = 0;
        }
        if (std::fabs(Band) < 1e-20f)
        {
            Band = 0;
        }
        return std::clamp(Low, -1.0f, 1.0f);
    }

    bool VoiceFilter::Set(std::uint32_t mode, const std::uint32_t coefficients[4], bool is3D, std::uint32_t channelCount)
    {
        const bool monoEQ = mode == I3DL2 && !is3D && channelCount == 1;
        if (mode == ParametricEQ || monoEQ)
        {
            return false;
        }
        const bool wasEnabled = enabled;
        enabled = mode == DLS2;
        if (enabled && !wasEnabled)
        {
            // No tail left from the last time it was on.
            Reset();
        }
        channels[0].Configure(coefficients[0], coefficients[1]);
        channels[1].Configure(coefficients[2], coefficients[3]);
        return true;
    }

    void VoiceFilter::Reset() noexcept
    {
        for (Channel& channel : channels)
        {
            channel.Low = 0;
            channel.Band = 0;
        }
    }

    void VoiceFilter::Run(float samples[2], std::uint32_t channelCount) noexcept
    {
        if (!enabled)
        {
            return;
        }
        samples[0] = channels[0].Run(samples[0]);
        if (channelCount == 1)
        {
            samples[1] = samples[0];
            return;
        }
        samples[1] = channels[1].Run(samples[1]);
    }
}
