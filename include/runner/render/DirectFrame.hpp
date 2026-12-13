#pragma once

#include <runner/render/NativeVertex.hpp>
#include <runner/render/RenderTypes.hpp>

#include <cstddef>
#include <memory>
#include <vector>

namespace runner::render
{
    /// Immutable image shared by consecutive direct frames. Replace it only when texels change.
    struct DirectImage
    {
        Extent Size;                   ///< Atlas extent in pixels.
        std::vector<std::byte> Texels; ///< Tightly packed BGRA8 rows.
    };

    /// A fully owned host picture for display independently of the title's recording stream.
    struct DirectFrame
    {
        /// A contiguous span of triangles under one scissor.
        struct Batch
        {
            Rect Clip;           ///< Visible area in surface pixels.
            std::uint32_t First; ///< First vertex in Vertices.
            std::uint32_t Count; ///< Number of vertices, a multiple of three.
        };

        Extent Size;                              ///< Drawable size, independent of the game's render resolution.
        std::shared_ptr<const DirectImage> Image; ///< Shared atlas sampled by the triangles.
        std::vector<NativeVertex> Vertices;       ///< Positions, UVs and colours in draw order.
        std::vector<Batch> Batches;               ///< Clipped runs in draw order.
    };
}
