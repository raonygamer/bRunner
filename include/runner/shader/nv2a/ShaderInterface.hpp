#pragma once

#include <array>
#include <cstdint>

/// @file
/// Descriptor bindings, varying locations and std140 uniform block layouts shared by translated shaders, the NV2A
/// layer filling their constants and the renderer binding them. Each block contains only vec4 arrays.

namespace runner::shader::nv2a
{
    /// Four floating-point components occupying one std140 uniform slot.
    using Vec4 = std::array<float, 4>;

    /// Number of vertex inputs addressable by the program.
    constexpr std::uint32_t AttributeCount = 16;
    /// Number of transform constants shared with fixed-function state.
    constexpr std::uint32_t ConstantRegisters = 192;
    /// Number of stages that can produce texture registers.
    constexpr std::uint32_t TextureStages = 4;
    /// Maximum regular combiner stages before the final combiner.
    constexpr std::uint32_t CombinerStages = 8;

    /// Descriptor set for sampled images, bound independently of the uniform blocks by render::binding.
    constexpr std::uint32_t TextureSet = 0;
    /// Descriptor set for the constants supplied by the NV2A layer.
    constexpr std::uint32_t UniformSet = 1;
    /// Vertex uniform block within UniformSet.
    constexpr std::uint32_t VertexConstantsBinding = 0;
    /// Fragment uniform block within UniformSet.
    constexpr std::uint32_t FragmentConstantsBinding = 1;
    /// Texture stage i binds at FirstTextureBinding + i.
    constexpr std::uint32_t FirstTextureBinding = 2;

    /// The vertex shader's outputs and the fragment shader's inputs.
    enum Varying : std::uint32_t
    {
        DiffuseVarying = 0,      ///< Front-face diffuse color.
        SpecularVarying = 1,     ///< Front-face specular color.
        BackDiffuseVarying = 2,  ///< Diffuse color for back faces under two-sided lighting.
        BackSpecularVarying = 3, ///< Specular color for back faces under two-sided lighting.
        /// Texture coordinates of stage i at FirstTextureVarying + i.
        FirstTextureVarying = 4,
        FogVarying = 8 ///< Fog factor in the first component.
    };

    /// Per-draw values shared by specialized and general vertex shaders.
    struct VertexConstants
    {
        /// The transform constants, which the fixed-function matrices share.
        std::array<Vec4, ConstantRegisters> Constants;
        /// The value of each attribute no array supplies.
        std::array<Vec4, AttributeCount> InlineAttributes;
        /// The target's width and height in pixels, the reciprocal of the depth range's maximum, and 0.
        Vec4 Surface;
        /// Bias and scale for the active fog curve.
        Vec4 Fog;

        /// The members in order, as vec4 array lengths.
        static constexpr std::array<std::uint32_t, 4> Members = { ConstantRegisters, AttributeCount, 1, 1 };
    };

    static_assert(sizeof(VertexConstants) == (ConstantRegisters + AttributeCount + 2) * 16);

    /// Per-draw values shared by specialized and general fragment shaders.
    struct FragmentConstants
    {
        /// First constant color of each regular combiner stage.
        std::array<Vec4, CombinerStages> Factor0;
        std::array<Vec4, CombinerStages> Factor1; ///< Second constant color of each regular combiner stage.
        std::array<Vec4, 2> FinalFactor;          ///< Two constant colors for the final combiner.
        Vec4 FogColor;                            ///< RGB fog color paired with the interpolated fog factor.
        /// The alpha test's reference, from 0 to 255, in x.
        Vec4 AlphaReference;
        /// Per-stage scale converting NV2A texel coordinates to normalized sampling coordinates.
        std::array<Vec4, TextureStages> TextureScale;
        /// Bump environment matrix in row order (00, 01, 10, 11) for each stage.
        std::array<Vec4, TextureStages> BumpMatrix;
        /// Luminance scale and offset in x and y for each bump environment stage.
        std::array<Vec4, TextureStages> BumpLuminance;
        /// Normalized step between taps in xy and taps per axis in z, one for stages without a box filter.
        std::array<Vec4, TextureStages> TextureSpread;
        /// Parameters supplied to the material writer at each stage.
        std::array<Vec4, TextureStages> MaterialParameters;

        /// Length of each vec4 array in uniform block order.
        static constexpr std::array<std::uint32_t, 10> Members = { CombinerStages, CombinerStages, 2, 1, 1, TextureStages, TextureStages, TextureStages, TextureStages, TextureStages };
    };

    static_assert(sizeof(FragmentConstants) == (2 * CombinerStages + 2 + 2 + 5 * TextureStages) * 16);

    /// The transform constants the fixed-function state lives in, as the NV2A's vertex processor keeps it (xemu's
    /// NV_IGRAPH_XF_XFCTX_* layout).
    namespace transform
    {
        /// First row of the fixed-function position transform.
        constexpr std::uint32_t CompositeMatrix = 0x00;
        /// First row of the projection transform.
        constexpr std::uint32_t ProjectionMatrix = 0x04;
        /// Model view matrix i at ModelViewMatrix + i * 8, its inverse at + 4.
        constexpr std::uint32_t ModelViewMatrix = 0x08;
        /// Eye-space plane coefficients for planar fog.
        constexpr std::uint32_t FogPlane = 0x39;
        /// Scale taking normalized coordinates into the NV2A viewport.
        constexpr std::uint32_t ViewportScale = 0x3A;
        /// Translation applied after viewport scaling.
        constexpr std::uint32_t ViewportOffset = 0x3B;
        /// Texture matrix i at TextureMatrix + i * 8.
        constexpr std::uint32_t TextureMatrix = 0x44;
    }
}
