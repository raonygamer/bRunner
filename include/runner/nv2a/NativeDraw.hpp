#pragma once

#include <cstdint>

/// @file
/// Runtime triangles that sample images owned by bRunner, interleaved with the title's 2D drawing.
namespace runner::nv2a
{
    /// Vertex of a runtime triangle drawn in order with the title's own 2D primitives.
    struct NativeVertex
    {
        float X = 0.f;                     ///< Horizontal position in title surface pixels.
        float Y = 0.f;                     ///< Vertical position in title surface pixels.
        float U = 0.f;                     ///< Horizontal image coordinate from zero to one.
        float V = 0.f;                     ///< Vertical image coordinate from zero to one.
        std::uint32_t Colour = 0xFFFFFFFF; ///< Multiplicative tint in RGBA byte order, read as 0xAABBGGRR.
    };

    /// Clipping rectangle for a native draw in title surface pixels.
    struct NativeClip
    {
        float Left = 0.f;   ///< Left edge, included in the draw.
        float Top = 0.f;    ///< Top edge, included in the draw.
        float Right = 0.f;  ///< Right edge, excluded from the draw.
        float Bottom = 0.f; ///< Bottom edge, excluded from the draw.
    };
}
