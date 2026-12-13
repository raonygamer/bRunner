#pragma once

#include <cstdint>

namespace runner::render
{
    /// Vertex of a runtime triangle in surface pixel coordinates.
    struct NativeVertex
    {
        float X = 0.f;                     ///< Horizontal position in surface pixels.
        float Y = 0.f;                     ///< Vertical position in surface pixels.
        float U = 0.f;                     ///< Horizontal image coordinate from zero to one.
        float V = 0.f;                     ///< Vertical image coordinate from zero to one.
        std::uint32_t Colour = 0xFFFFFFFF; ///< Multiplicative tint in RGBA byte order, read as 0xAABBGGRR.
        float Depth = 0.f;                 ///< Normalized surface depth, zero at the near plane.
    };
}
