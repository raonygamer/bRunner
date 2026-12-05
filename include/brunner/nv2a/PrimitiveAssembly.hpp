#pragma once

#include <brunner/Export.hpp>

#include <brunner/render/DrawTypes.hpp>

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace brunner::nv2a
{
    // NV097_SET_BEGIN_END's primitive types.
    enum class Primitive : std::uint8_t
    {
        None = 0,
        Points = 1,
        Lines = 2,
        LineLoop = 3,
        LineStrip = 4,
        Triangles = 5,
        TriangleStrip = 6,
        TriangleFan = 7,
        Quads = 8,
        QuadStrip = 9,
        Polygon = 10
    };

    // The renderer's topology a primitive type draws as, where it has one.
    BRUNNER_API std::optional<render::Topology> topologyOf(Primitive primitive) noexcept;

    // Whether the primitive's vertices must be rewritten into another topology's.
    BRUNNER_API bool needsRewrite(Primitive primitive) noexcept;

    // Rewrites vertices, the indices of a primitive's vertices in drawing order, into
    // indices of topologyOf(primitive): quads and quad strips into triangles, polygons
    // into a fan, line loops into a closed strip. Others are copied. Incomplete
    // primitives at the end are dropped.
    BRUNNER_API void rewritePrimitive(Primitive primitive, std::span<const std::uint32_t> vertices, std::vector<std::uint32_t>& out);
}
