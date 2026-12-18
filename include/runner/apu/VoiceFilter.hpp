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

    /// A one-pole low pass set by how far it lowers one frequency: the filter the library sets for an I3DL2
    /// source's direct path, and a mod's path loss.
    ///
    /// @note DSOUND 0x220EC2 solves the pole for a power gain at the reference frequency, as EAX and OpenAL do, and
    ///       writes it to the voice processor as a 16-bit fraction, which Set keeps.
    class RUNNER_API HFFilter
    {
    public:
        /// Sets the pole, keeping the filter's history. A level of 0 passes samples unchanged.
        ///
        /// @param level Gain at @p reference relative to low frequencies, in hundredths of a decibel, 0 or below.
        /// @param reference Frequency in hertz at which @p level applies, below half of @p rate.
        /// @param rate Samples a second the filter runs at.
        void Set(std::int32_t level, float reference, float rate) noexcept;
        /// Clears the history without changing the pole.
        void Reset() noexcept;

        /// @return Whether samples pass through it.
        bool IsEnabled() const noexcept
        {
            return pole != 0;
        }

        /// Filters one sample.
        ///
        /// @param input Unfiltered sample.
        /// @param channel Channel index, 0 or 1, whose history it uses.
        /// @return The filtered sample, or @p input while disabled.
        float Run(float input, std::uint32_t channel) noexcept
        {
            if (pole == 0)
            {
                return input;
            }
            float& last = history[channel];
            last = input + pole * (last - input);
            return last;
        }

    private:
        float pole = 0;               ///< Share of the last output kept in the next, 0 when disabled.
        float history[2] = {};        ///< Last output of each channel.
        std::int32_t solvedLevel = 0; ///< Level the pole was solved for.
        float solvedReference = 0;    ///< Frequency the pole was solved for.
        float solvedRate = 0;         ///< Sample rate the pole was solved for.
    };
}
