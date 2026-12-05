#pragma once

#include <brunner/Export.hpp>

#include <cstdint>

namespace brunner::apu
{
    // Decodes one Xbox ADPCM block: per channel a 4-byte header (the first sample and the
    // step index), then 8 groups of 4 bytes per channel, channels interleaved. Writes 65
    // interleaved frames, of which a voice plays the first 64.
    BRUNNER_API void decodeADPCMBlock(const std::uint8_t* block, std::uint32_t channels, std::int16_t* frames) noexcept;
}
