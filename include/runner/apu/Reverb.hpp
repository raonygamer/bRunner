#pragma once

#include <runner/Export.hpp>

#include <cstdint>
#include <span>
#include <vector>

namespace runner::apu
{
    /// The XDK's I3DL2 reverb as its DSP program runs it: a 24 kHz core, delays in samples at that rate. The
    /// effects images of XDK titles share the same program.
    class RUNNER_API Reverb
    {
    public:
        /// Room response requested through the DirectSound listener.
        struct Listener
        {
            float Values[12]; ///< I3DL2 fields in API order, converted to floats before coefficient design.
        };

        /// Allocates the fixed delay lines before the output thread begins mixing.
        Reverb();

        /// Installs the first room immediately and fades subsequent changes through silence.
        ///
        /// @param listener Room parameters to convert into delay taps, coefficients and gains.
        void Set(const Listener& listener);
        /// Adds the room response to the front and rear speaker pairs.
        ///
        /// @param send Mono send at 48 kHz.
        /// @param out Six interleaved channels per input frame, mixed in place.
        void Run(std::span<const float> send, std::span<float> out);

    private:
        /// One-pole low-pass section retaining history between calls.
        struct RUNNER_API Pole
        {
            float A = 0; ///< Feedback coefficient applied to the last output.
            float B = 0; ///< Feedforward coefficient applied to the current input.
            float Z = 0; ///< Previous output sample.

            /// Advances the low-pass recurrence.
            ///
            /// @param x Current input sample.
            /// @return Filtered sample with a small bias to avoid denormals.
            float Run(float x) noexcept;
        };

        /// Circular delay storage for a branch of the reverb.
        struct RUNNER_API Line
        {
            std::vector<float> Samples; ///< Fixed-length history in core-rate samples.
            std::uint32_t Write = 0;    ///< Next insertion index, also the oldest entry.

            /// Reads a tap relative to the write position.
            ///
            /// @param delay Delay in core samples, wrapping at the line length.
            /// @return Delayed sample, with a full turn reading the oldest sample.
            float At(std::uint32_t delay) const noexcept;
            /// Appends a core sample and advances the write position.
            ///
            /// @param x Sample replacing the oldest entry.
            void Put(float x) noexcept;
        };

        /// Coefficients, delay taps and filter history for one room.
        struct Parameters
        {
            std::uint32_t Reflections; ///< Delay to the common first reflection.
            std::uint32_t Taps[4];     ///< Per-speaker early reflection delays.
            std::uint32_t Inputs[4];   ///< Delays feeding the late response from the input history.
            std::uint32_t Chain[8];    ///< Two taps for each stage of the diffusion chain.
            std::uint32_t Combs[4];    ///< Feedback delay for each early reflection.
            std::uint32_t Echo;        ///< Delay shared by the front and rear echo paths.
            float Early[4];            ///< Amplitude of the early response for each speaker.
            float Late;                ///< Gain applied to diffusion and echoes.
            float Diffusion[8];        ///< Signed contributions of paired taps to each late response.
            float Rest;                ///< Amount of the direct chain signal mixed into each echo.
            float Cross;               ///< Coupling from the front and rear sum into the loops.
            Pole InputLowPass;         ///< Room high-frequency loss before decimation.
            Pole ChainLowPass[3];      ///< Damping between stages of the diffusion chain.
            Pole LoopLowPass[4];       ///< Frequency-dependent decay of each feedback loop.
            Pole EchoLowPass[2];       ///< Damping in the front and rear echo lines.
        };

        /// Total histories for the chain, combs, feedback loops and echoes.
        static constexpr std::uint32_t LineCount = 14;
        /// Capacity of each history in samples at the core rate.
        static constexpr int LineLengths[LineCount] = { 6000, 6000, 6000, 6000, 680, 612, 640, 720, 1392, 1684, 2044, 2476, 24000, 24000 };

        /// Converts room gains into a low-pass recurrence.
        ///
        /// @param hundredths Base gain in hundredths of a decibel.
        /// @param highFrequency Relative high-frequency gain in the same units.
        /// @param reference High-frequency reference in hertz.
        /// @param rate Sample rate of this filter stage.
        /// @return Section with cleared sample history.
        static Pole Design(int hundredths, int highFrequency, float reference, float rate);
        /// Advances the delay network by one core tick.
        ///
        /// @param x Filtered mono send.
        /// @param out Front and rear stereo pairs before fading.
        void Frame(float x, float out[4]) noexcept;
        /// Advances the room transition and swaps parameters at silence.
        void UpdateFade() noexcept;

        Line lines[LineCount];  ///< Histories reused across output blocks.
        Parameters now{};       ///< Room currently generating output.
        Parameters next{};      ///< Pending room to install once the old response fades out.
        Listener requested{};   ///< Last room requested, including any transition still in progress.
        bool on = false;        ///< Whether the first room has been configured.
        bool pending = false;   ///< Whether a new room is waiting for the fade through zero.
        float fade = 1;         ///< Linear transition gain applied to the wet signal.
        float held[4] = {};     ///< Four speaker samples held between core ticks.
        std::uint32_t tick = 0; ///< Input sample counter whose parity selects the 24 kHz core ticks.
    };
}
