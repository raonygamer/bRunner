#pragma once

#include <runner/d3d/D3DLayout.hpp>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

/// Direct3D submission of vertices supplied in title memory.
namespace runner::d3d
{
    /// Gathers the vertex shader inputs into consecutive inline vertices.
    /// @param spans Input runs in shader order, with the final skip set for the draw.
    /// @param count Number of vertices.
    /// @param source First input of the first vertex.
    /// @param packed Separate storage for all the runs of all vertices.
    /// @note CDevice_SetStateUP computes signed skips between inputs at 0x270CCA in
    ///       the USA release. DrawVerticesUP includes the stride in the last skip at 0x269D0D.
    inline void PackVertices(std::span<const layout::UPSpan> spans, std::uint32_t count, const std::byte* source, std::byte* packed)
    {
        std::ptrdiff_t sourceStride = 0;
        std::size_t packedStride = 0;
        for (const auto& span : spans)
        {
            const auto bytes = span.Words * 4;
            sourceStride += std::ptrdiff_t{ bytes } + span.Skip;
            packedStride += bytes;
        }

        for (const auto& span : spans)
        {
            // Choose the copy width once per input so short runs compile to loads and stores.
            const auto copy = [&](std::size_t bytes)
            {
                for (std::uint32_t vertex = 0; vertex < count; ++vertex)
                {
                    std::memcpy(packed + vertex * packedStride, source + vertex * sourceStride, bytes);
                }
            };
            switch (span.Words)
            {
            case 1:
                copy(4);
                break;
            case 2:
                copy(8);
                break;
            case 3:
                copy(12);
                break;
            case 4:
                copy(16);
                break;
            case 5:
                copy(20);
                break;
            case 6:
                copy(24);
                break;
            case 7:
                copy(28);
                break;
            case 8:
                copy(32);
                break;
            default:
                copy(span.Words * 4);
                break;
            }
            packed += span.Words * 4;
            source += std::ptrdiff_t{ span.Words * 4 } + span.Skip;
        }
    }
}
