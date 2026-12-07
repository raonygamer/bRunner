#pragma once

#include <runner/Export.hpp>

#include <cstdint>
#include <vector>

// Shaders for what bRunner draws itself in order with the title (nv2a::NativeVertex).
namespace runner::shader::nv2a
{
    // The image the fragment shader samples.
    constexpr std::uint32_t NativeImageBinding = 2;

    // Takes a vertex's position in the surface's pixels (location 0) to clip space by the
    // vec4 at VertexConstantsBinding, its scale in x and y and its offset in z and w, and
    // passes its image coordinates (location 1) and colour (location 2) on.
    RUNNER_API std::vector<std::uint32_t> writeNativeVertexShader();
    // The image at NativeImageBinding at the coordinates, times the colour.
    RUNNER_API std::vector<std::uint32_t> writeNativeFragmentShader();
}
