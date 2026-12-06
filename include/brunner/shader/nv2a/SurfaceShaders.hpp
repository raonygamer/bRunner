#pragma once

#include <brunner/Export.hpp>

#include <cstdint>
#include <vector>

// Shaders that move a surface between its color and zeta views. The console draws both
// into the same memory, so a title can draw into memory as one and use it as the other:
// an A8R8G8B8 texel's alpha, red and green bytes are a Z24S8 texel's depth, from its most
// significant byte down, and its blue byte the stencil.
//
// Both draw with writeDisplayVertexShader's triangle, reading the source texel for texel.
namespace brunner::shader::nv2a
{
    // The binding of the source surface.
    constexpr std::uint32_t SurfaceSourceBinding = 2;

    // Writes the depth of a Z24S8 source's depth view as A8R8G8B8 colors, with the stencil
    // byte as zero.
    BRUNNER_API std::vector<std::uint32_t> writeDepthToColorShader();
    // Writes the depth an A8R8G8B8 source's colors hold, as a Z24S8 target's depth.
    BRUNNER_API std::vector<std::uint32_t> writeColorToDepthShader();
    // Writes a zeta source's depth as the target's depth, the source stretched over it.
    BRUNNER_API std::vector<std::uint32_t> writeDepthCopyShader();
}
