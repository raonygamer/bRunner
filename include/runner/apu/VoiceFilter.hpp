#pragma once

#include <runner/Export.hpp>

#include <cstdint>

namespace runner::apu
{
    /// A voice's DLS2 low pass, as the library sets it in the voice processor's FCA and FCB registers: a state
    /// variable filter at the mixer's rate.
    class RUNNER_API VoiceFilter
    {
    public:
        /// DSFILTERDESC modes, the low two bits.
        enum Mode : std::uint32_t
        {
            Bypass = 0,       ///< Leave samples unchanged.
            DLS2 = 1,         ///< Apply the state variable low-pass.
            ParametricEQ = 2, ///< Unsupported equalizer request that leaves the prior mode intact.
            /// 3D voices; mono 2D voices read it as DLS2 plus parametric EQ.
            I3DL2 = 3
        };

        /// Applies the requested voice processor mode.
        ///
        /// @param mode Low two mode bits from DSFILTERDESC.
        /// @param coefficients Cutoff and resonance words for both channels.
        /// @param is3D Whether this is a spatial voice.
        /// @param channelCount Source channels used to interpret mode three.
        /// @return False for unsupported parametric EQ, leaving the prior configuration intact.
        bool Set(std::uint32_t mode, const std::uint32_t coefficients[4], bool is3D, std::uint32_t channelCount);
        /// Clears the low and band histories without changing the coefficients.
        void Reset() noexcept;
        /// Filters a frame in place when DLS2 is active.
        ///
        /// @param samples One sample per input channel.
        /// @param channelCount One for mono or two for stereo.
        void Run(float samples[2], std::uint32_t channelCount) noexcept;

    private:
        /// State of one low-pass section between consecutive samples.
        struct RUNNER_API Channel
        {
            float Frequency = 1; ///< Normalized frequency coefficient limited to the stable range.
            float Damping = 1;   ///< Resonance control derived from the second register word.
            float Low = 0;       ///< Low-pass integrator history.
            float Band = 0;      ///< Band-pass integrator history.

            /// Updates coefficients while preserving filter history.
            ///
            /// @param cutoff Signed octave offset in the low 16 bits.
            /// @param resonance Unsigned damping control in the low 16 bits.
            void Configure(std::uint32_t cutoff, std::uint32_t resonance) noexcept;
            /// Advances the channel's state by one frame.
            ///
            /// @param input Unfiltered sample.
            /// @return Low-pass output clipped to the unit range.
            float Run(float input) noexcept;
        };

        /// The second coefficient pair is a stereo voice's right channel.
        Channel channels[2];
        bool enabled = false; ///< Whether frames pass through the low-pass sections.
    };
}
