#include <runner/apu/ADPCM.hpp>

#include <algorithm>

namespace runner::apu
{
    namespace
    {
        constexpr std::uint32_t HeaderBytes = 4; ///< Per-channel bytes preceding the packed sample groups.
        constexpr std::uint32_t Groups = 8;      ///< Number of payload groups per channel in one Xbox block.
        constexpr std::uint32_t GroupBytes = 4;  ///< Bytes belonging to one channel before interleaving resumes.
    }

    void DecodeADPCMBlock(const std::uint8_t* block, std::uint32_t channels, std::int16_t* frames) noexcept
    {
        const std::uint8_t* const data = block + channels * HeaderBytes;
        for (std::uint32_t channel = 0; channel < channels; channel++)
        {
            const std::uint8_t* const header = block + channel * HeaderBytes;
            int predictor = static_cast<std::int16_t>(header[0] | header[1] << 8);
            ADPCMPredictor state{ predictor, std::min<int>(header[2], 88) };
            frames[channel] = static_cast<std::int16_t>(predictor);
            for (std::uint32_t group = 0; group < Groups; group++)
            {
                const std::uint8_t* const bytes = data + (group * channels + channel) * GroupBytes;
                for (std::uint32_t nibble = 0; nibble < GroupBytes * 2; nibble++)
                {
                    const int code = bytes[nibble / 2] >> (nibble & 1) * 4 & 15;
                    state.Advance(code);
                    frames[(1 + group * 8 + nibble) * channels + channel] = static_cast<std::int16_t>(state.Value);
                }
            }
        }
    }
}
