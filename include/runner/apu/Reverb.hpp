#pragma once

#include <runner/Export.hpp>

#include <cstdint>
#include <span>
#include <vector>

namespace runner::apu
{
    // The XDK's I3DL2 reverb as its DSP program runs it: a 24 kHz core, delays in samples at
    // that rate. The effects images of XDK titles share the same program.
    class RUNNER_API Reverb
    {
    public:
        // DSI3DL2LISTENER's twelve values, as floats: room, room HF, room rolloff, decay
        // time, decay HF ratio, reflections, reflections delay, reverb, reverb delay,
        // diffusion, density, HF reference.
        struct Listener
        {
            float Values[12];
        };

        Reverb();

        // A change fades the output out, swaps, then fades back in.
        void Set(const Listener& listener);
        // Adds the reverb of send, one sample per 48 kHz frame, to the front and back pairs
        // of out, which holds six-channel frames.
        void Run(std::span<const float> send, std::span<float> out);

    private:
        struct RUNNER_API Pole
        {
            float A = 0;
            float B = 0;
            float Z = 0;

            float Run(float x) noexcept;
        };

        struct RUNNER_API Line
        {
            std::vector<float> Samples;
            std::uint32_t Write = 0;

            float At(std::uint32_t delay) const noexcept;
            void Put(float x) noexcept;
        };

        struct Parameters
        {
            std::uint32_t Reflections;
            std::uint32_t Taps[4];
            std::uint32_t Inputs[4];
            std::uint32_t Chain[8];
            std::uint32_t Combs[4];
            std::uint32_t Echo;
            float Early[4];
            float Late;
            float Diffusion[8];
            float Rest;
            float Cross;
            Pole InputLowPass;
            Pole ChainLowPass[3];
            Pole LoopLowPass[4];
            Pole EchoLowPass[2];
        };

        static constexpr std::uint32_t LineCount = 14;
        static constexpr int LineLengths[LineCount] = { 6000, 6000, 6000, 6000, 680, 612, 640, 720, 1392, 1684, 2044, 2476, 24000, 24000 };

        static Pole Design(int hundredths, int highFrequency, float reference, float rate);
        void Frame(float x, float out[4]) noexcept;
        void UpdateFade() noexcept;

        Line lines[LineCount];
        Parameters now{};
        Parameters next{};
        bool on = false;
        bool pending = false;
        float fade = 1;
        float held[4] = {};
        std::uint32_t tick = 0;
    };
}
