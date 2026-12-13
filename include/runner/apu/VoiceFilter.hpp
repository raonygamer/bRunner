#pragma once

#include <runner/Export.hpp>

#include <cstdint>

namespace runner::apu
{
    // A voice's DLS2 low pass, as the library sets it in the voice processor's FCA and FCB
    // registers: a state variable filter at the mixer's rate.
    class RUNNER_API VoiceFilter
    {
    public:
        // DSFILTERDESC modes, the low two bits.
        enum Mode : std::uint32_t
        {
            Bypass = 0,
            DLS2 = 1,
            ParametricEQ = 2,
            // 3D voices; mono 2D voices read it as DLS2 plus parametric EQ.
            I3DL2 = 3
        };

        // Fails for the parametric EQ, which is not reproduced; the filter keeps the last
        // one accepted.
        bool Set(std::uint32_t mode, const std::uint32_t coefficients[4], bool is3D, std::uint32_t channelCount);
        void Reset() noexcept;
        // Filters a frame of up to two channels in place.
        void Run(float samples[2], std::uint32_t channelCount) noexcept;

    private:
        struct RUNNER_API Channel
        {
            float Frequency = 1;
            float Damping = 1;
            float Low = 0;
            float Band = 0;

            void Configure(std::uint32_t cutoff, std::uint32_t resonance) noexcept;
            float Run(float input) noexcept;
        };

        // The second coefficient pair is a stereo voice's right channel.
        Channel channels[2];
        bool enabled = false;
    };
}
