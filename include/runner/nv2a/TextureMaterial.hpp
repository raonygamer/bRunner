#pragma once

#include <runner/render/RenderTypes.hpp>
#include <runner/shader/nv2a/FragmentShaderTranslator.hpp>

#include <bjit/guest/Memory.hpp>

#include <array>
#include <cstdint>
#include <vector>

namespace runner::nv2a
{
    // What draws sampling one of the title's textures read in its place: the color Writer
    // makes from a data texture, which takes the texture's stage, sampler state and
    // coordinates, so that a module can draw what the texture stands for at any
    // resolution, as glyph outlines in place of a font's bitmap.
    struct TextureMaterial
    {
        // The address of the title's texture's texels, as its header's data has it, which
        // the draws that sample it give.
        bjit::guest::Address Texture = 0;
        shader::nv2a::MaterialWriter Writer = nullptr;
        // The data texture: Size's rows of 32-bit words, each read as a BGRA8 texel, blue
        // the lowest byte, then each of its other levels', each half the last's size,
        // rounded down to no less than 1. A material of more than one level is sampled
        // linearly, within each level and between them, whatever the title's filters, so
        // that its writer can choose the level.
        render::Extent Size;
        std::uint32_t Levels = 1;
        std::vector<std::uint32_t> Texels;
    };

    // The parameters a material's writer reads, as a vec4.
    using MaterialParameters = std::array<float, 4>;
}
