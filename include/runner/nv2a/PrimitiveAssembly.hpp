#pragma once

#include <runner/Export.hpp>

#include <runner/render/DrawTypes.hpp>

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace runner::nv2a
{
    /// Primitive types encoded in the NV097_SET_BEGIN_END method.
    enum class Primitive : std::uint8_t
    {
        None = 0,          ///< Ends the current primitive.
        Points = 1,        ///< Each vertex is an independent point.
        Lines = 2,         ///< Consecutive pairs form independent segments.
        LineLoop = 3,      ///< Connected segments with a final segment back to the first point.
        LineStrip = 4,     ///< Connected segments without an implicit return to the start.
        Triangles = 5,     ///< Independent groups of three vertices.
        TriangleStrip = 6, ///< Triangles sharing the preceding two vertices with alternating winding.
        TriangleFan = 7,   ///< Triangles sharing the first vertex and consecutive outer pairs.
        Quads = 8,         ///< Independent groups of four vertices.
        QuadStrip = 9,     ///< Successive pairs extend the previous quad along a common edge.
        Polygon = 10       ///< One polygon drawn as a fan about its first vertex.
    };

    /// Selects the renderer topology after any required index conversion.
    ///
    /// @param primitive Kelvin primitive type.
    /// @return Compatible topology, or no value for None or an unknown type.
    RUNNER_API std::optional<render::Topology> TopologyOf(Primitive primitive) noexcept;

    /// Checks whether the original index sequence needs conversion.
    ///
    /// @param primitive Kelvin primitive type.
    /// @return True for line loops, quads and quad strips.
    RUNNER_API bool NeedsRewrite(Primitive primitive) noexcept;

    /// Rewrites indices for the topology selected by TopologyOf.
    ///
    /// Splits complete quads and quad strips into triangles, dropping incomplete trailing vertices. A loop with
    /// at least two points becomes a closed strip. All other sequences are copied, including polygons rendered as
    /// fans.
    ///
    /// @param primitive Kelvin primitive type.
    /// @param vertices Indices in draw order, independent of the output vector.
    /// @param out Destination cleared before writing the new indices.
    RUNNER_API void RewritePrimitive(Primitive primitive, std::span<const std::uint32_t> vertices, std::vector<std::uint32_t>& out);
}
