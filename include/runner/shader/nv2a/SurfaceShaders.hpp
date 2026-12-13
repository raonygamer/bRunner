#pragma once

#include <runner/Export.hpp>

#include <cstdint>
#include <vector>

/// @file
/// Shaders that move a surface between its color and zeta views. The console draws both into the same memory. The
/// alpha, red and green bytes of A8R8G8B8 hold the depth of Z24S8 from most to least significant, and the blue
/// byte holds stencil.
///
/// The conversion passes use the triangle from WriteDisplayVertexShader to read the source texel for texel.

namespace runner::shader::nv2a
{
    /// Texture binding for the color or depth view to read.
    constexpr std::uint32_t SurfaceSourceBinding = 2;

    /// Writes the depth of a Z24S8 source as A8R8G8B8 colors with a zero stencil byte.
    ///
    /// Integers below 2^24 and their quotients by powers of two are exact in floats, so the bytes come out whole
    /// without integer operations.
    ///
    /// @return SPIR-V fragment module for the color view.
    RUNNER_API std::vector<std::uint32_t> WriteDepthToColorShader();
    /// Writes the depth an A8R8G8B8 source's colors hold, as a Z24S8 target's depth.
    ///
    /// @return SPIR-V fragment module reconstructing depth from alpha, red and green.
    RUNNER_API std::vector<std::uint32_t> WriteColorToDepthShader();
    /// Writes a zeta source's depth as the target's depth, the source stretched over it.
    ///
    /// @return SPIR-V fragment module that resamples depth.
    RUNNER_API std::vector<std::uint32_t> WriteDepthCopyShader();
}
