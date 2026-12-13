#pragma once

#include <runner/Export.hpp>

#include <cstdint>

/// Audio decoding, spatialization, mixing and DSP effects.
namespace runner::apu
{
    /// Decodes one Xbox ADPCM block into interleaved signed PCM.
    ///
    /// @param block Four header bytes per channel followed by eight interleaved groups of four bytes per channel.
    /// @param channels Number of channels encoded together.
    /// @param frames Destination for 65 frames including the predictor. The voice plays the first 64.
    RUNNER_API void DecodeADPCMBlock(const std::uint8_t* block, std::uint32_t channels, std::int16_t* frames) noexcept;
}
