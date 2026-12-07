#pragma once

#include <cstdint>

// What bRunner draws itself, for the runtime, in order with the title's drawing: triangles
// that sample an image of bRunner's own, as the title's 2D drawing samples its textures.
namespace runner::nv2a
{
    // A vertex of a native draw: where it is on the surface the title draws into, in the
    // surface's pixels; where on the image it reads, from 0 to 1 across and down it; and
    // the colour the image is multiplied by, its bytes red, green, blue and alpha in memory
    // order, as 0xAABBGGRR reads.
    struct NativeVertex
    {
        float X = 0.f;
        float Y = 0.f;
        float U = 0.f;
        float V = 0.f;
        std::uint32_t Colour = 0xFFFFFFFF;
    };

    // Where a native draw is cut, in the surface's pixels: its left, top, right and bottom.
    struct NativeClip
    {
        float Left = 0.f;
        float Top = 0.f;
        float Right = 0.f;
        float Bottom = 0.f;
    };
}
