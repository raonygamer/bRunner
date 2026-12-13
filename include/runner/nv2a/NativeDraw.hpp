#pragma once

#include <runner/render/NativeVertex.hpp>

/// @file
/// Runtime triangles that sample images owned by bRunner, interleaved with the title's 2D drawing.
namespace runner::nv2a
{
    /// Shared layout for native drawing in a game pass or independent of it.
    using render::NativeVertex;

    /// Clipping rectangle for a native draw in title surface pixels.
    struct NativeClip
    {
        float Left = 0.f;   ///< Left edge, included in the draw.
        float Top = 0.f;    ///< Top edge, included in the draw.
        float Right = 0.f;  ///< Right edge, excluded from the draw.
        float Bottom = 0.f; ///< Bottom edge, excluded from the draw.
    };
}
