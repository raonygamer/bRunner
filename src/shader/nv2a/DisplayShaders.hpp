#pragma once

#include <cstdint>
#include <vector>

// Shaders for what the console's display does with the frame after the GPU has drawn it:
// the gamma ramp its palette applies on the way to the screen.
namespace blackout::shader::nv2a
{
    // The bindings of the gamma pass's fragment shader.
    constexpr std::uint32_t DisplaySourceBinding = 2;
    // A 256 by 1 texture whose texel i holds the red, green and blue ramps' entry i.
    constexpr std::uint32_t DisplayRampBinding = 3;
    constexpr std::uint32_t DisplayRampEntries = 256;

    // Draws a triangle covering the target from three vertices without attributes,
    // passing texture coordinates from 0 to 1 across it.
    std::vector<std::uint32_t> writeDisplayVertexShader();
    // Looks each channel of the source up in the ramp.
    std::vector<std::uint32_t> writeGammaFragmentShader();
}
