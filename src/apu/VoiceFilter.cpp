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

    // The pole of y = x + a (y' - x) whose power gain at the reference is the level's
    // (DSOUND 0x220EC2), rounded down to the register's 16-bit fraction.
    void HFFilter::Set(std::int32_t level, float reference, float rate) noexcept
    {
        if (level == solvedLevel && reference == solvedReference && rate == solvedRate)
        {
            return;
        }
        solvedLevel = level;
        solvedReference = reference;
        solvedRate = rate;
        if (level >= 0 || !(reference > 0) || !(rate > 0))
        {
            pole = 0;
            return;
        }
        constexpr double Pi = 3.14159265358979323846;
        constexpr double Largest = 65535.0 / 65536.0;
        const double c = std::cos(2 * Pi * reference / rate);
        const double g = std::pow(10.0, std::max(level, -10000) / 1000.0);
        const double root = std::sqrt(std::max(2 * g * (1 - c) - g * g * (1 - c * c), 0.0));
        const double a = (1 - g * c - root) / (1 - g);
        pole = a >= 1 ? float(Largest) : float(std::floor(std::max(a, 0.0) * 65536) / 65536);
    }

    void HFFilter::Reset() noexcept
    {
        history[0] = history[1] = 0;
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
