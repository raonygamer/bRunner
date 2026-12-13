#pragma once

#include <runner/render/RenderTypes.hpp>
#include <runner/shader/nv2a/FragmentShaderTranslator.hpp>

#include <bjit/guest/Memory.hpp>

#include <array>
#include <cstdint>
#include <vector>

namespace runner::nv2a
{
    /// Replaces a title texture lookup with shader code that interprets a data texture.
    ///
    /// The replacement uses the original 2D stage and coordinates. For example, a material can render glyph
    /// outlines at the draw resolution in place of a fixed-size font bitmap.
    struct TextureMaterial
    {
        /// Texel address from the title's texture header used to match draws.
        bjit::guest::Address Texture = 0;
        /// Shader writer retained by material number for later translation.
        ///
        /// @note The writer must remain callable during shader creation, even after a queued detachment.
        shader::nv2a::MaterialWriter Writer = nullptr;
        /// Nonzero dimensions of the base data level in texels.
        render::Extent Size;
        /// Level count from one to sixteen. Multiple levels force linear filtering within and between levels so
        /// the writer can select the level.
        std::uint32_t Levels = 1;
        /// Owned BGRA8 words with blue in the low byte, tightly packed by row and then by mip level. Each
        /// successive level halves both dimensions, rounding down with a minimum of one.
        std::vector<std::uint32_t> Texels;
    };

    /// Four values supplied to the material writer for a draw, initially all zero.
    using MaterialParameters = std::array<float, 4>;
}
