#pragma once

#include <brunner/Export.hpp>

#include <cstdint>
#include <vector>

// Shaders for what the console's display does with the frame after the GPU has drawn it:
// the gamma ramp its palette applies on the way to the screen.
namespace brunner::shader::nv2a
{
    // The bindings of the gamma pass's fragment shader.
    constexpr std::uint32_t DisplaySourceBinding = 2;
    // A 256 by 1 texture whose texel i holds the red, green and blue ramps' entry i.
    constexpr std::uint32_t DisplayRampBinding = 3;
    constexpr std::uint32_t DisplayRampEntries = 256;

    // Draws a triangle covering the target from three vertices without attributes,
    // passing texture coordinates from 0 to 1 across it.
    BRUNNER_API std::vector<std::uint32_t> writeDisplayVertexShader();
    // Looks each channel of the source up in the ramp.
    BRUNNER_API std::vector<std::uint32_t> writeGammaFragmentShader();
    // Writes the source's colour, at DisplaySourceBinding, as it is: for the surfaces bRunner
    // resamples into targets of other sizes.
    BRUNNER_API std::vector<std::uint32_t> writeCopyFragmentShader();
    // Multiplies the source's colour, at DisplaySourceBinding, by a matrix whose red,
    // green and blue rows are three vec4 at FragmentConstantsBinding, for the renderer's
    // colour filter: not the console's, but what bRunner shows its frames through.
    BRUNNER_API std::vector<std::uint32_t> writeColourMatrixFragmentShader();
    // Encodes the source's colour, at DisplaySourceBinding, taken as SDR at gamma 2.2, as
    // HDR10: PQ over BT.2020's primaries, its white at the paper white's nits and nothing
    // past the peak's, its highlights lifted toward the peak where asked; for the
    // renderer's HDR output (render::HDROutputConstants).
    BRUNNER_API std::vector<std::uint32_t> writeHDR10FragmentShader();
}
