#pragma once

#include <runner/Export.hpp>

#include <algorithm>
#include <cstdint>
#include <span>

/// Audio decoding, spatialization, mixing and DSP effects.
namespace runner::apu
{
    /// IMA state shared by the Xbox block encoder and decoder.
    struct ADPCMPredictor
    {
        int Value; ///< Most recent reconstructed PCM value.
        int Index; ///< Current quantizer step index (0 to 88).

        /// @param code One four-bit sign and magnitude code.
        void Advance(int code) noexcept
        {
            const int step = StepSize[Index];
            const int delta = (step >> 3) + (code & 1 ? step >> 2 : 0) + (code & 2 ? step >> 1 : 0) + (code & 4 ? step : 0);
            Value = std::clamp(Value + (code & 8 ? -delta : delta), -32768, 32767);
            Index = std::clamp(Index + IndexStep[code], 0, 88);
        }

        /// @param sample Next source sample.
        /// @return Code that advances the decoder towards the sample.
        int Encode(int sample) noexcept
        {
            const int delta = sample - Value;
            const int magnitude = delta < 0 ? -delta : delta;
            const int code = std::min(7, (magnitude * 4) / StepSize[Index]) | (delta < 0 ? 8 : 0);
            Advance(code);
            return code;
        }

    private:
        /// Adjustment of the IMA step index by magnitude code.
        static constexpr int IndexStep[16] = { -1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8 };
        /// Predictor step in PCM units for each clamped IMA index.
        static constexpr int StepSize[89] = {
            7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21,
            23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66,
            73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209,
            230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658,
            724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066,
            2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484,
            7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350,
            22385, 24623, 27086, 29794, 32767
        };
    };

    /// Encodes 64 playable mono samples. The predictor starts each block at the
    /// exact source value. The high nibble of the last byte is outside playback.
    ///
    /// @param frames Source PCM.
    /// @param block Destination Xbox ADPCM block.
    /// @param index Step index returned for the previous block, or an initial estimate.
    /// @return Step index to carry into the next block.
    inline int EncodeMonoADPCMBlock(std::span<const std::int16_t, 64> frames, std::span<std::uint8_t, 36> block, int index) noexcept
    {
        ADPCMPredictor state{ frames[0], std::clamp(index, 0, 88) };
        block[0] = static_cast<std::uint8_t>(frames[0]);
        block[1] = static_cast<std::uint8_t>(static_cast<std::uint16_t>(frames[0]) >> 8);
        block[2] = static_cast<std::uint8_t>(state.Index);
        block[3] = 0;
        for (std::size_t i = 1; i < 63; i += 2)
        {
            const int low = state.Encode(frames[i]);
            block[4 + i / 2] = static_cast<std::uint8_t>(low | (state.Encode(frames[i + 1]) << 4));
        }
        block[35] = static_cast<std::uint8_t>(state.Encode(frames[63]));
        return state.Index;
    }

    /// Decodes one Xbox ADPCM block into interleaved signed PCM.
    ///
    /// @param block Four header bytes per channel followed by eight interleaved groups of four bytes per channel.
    /// @param channels Number of channels encoded together.
    /// @param frames Destination for 65 frames including the predictor. The voice plays the first 64.
    RUNNER_API void DecodeADPCMBlock(const std::uint8_t* block, std::uint32_t channels, std::int16_t* frames) noexcept;
}
