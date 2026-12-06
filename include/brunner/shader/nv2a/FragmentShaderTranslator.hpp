#pragma once

#include <brunner/Export.hpp>

#include <brunner/shader/nv2a/ShaderInterface.hpp>
#include <brunner/shader/spirv/ShaderWriter.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace brunner::shader::nv2a
{
    // What a texture stage samples, as far as the shader's code is concerned.
    enum class TextureKind : std::uint8_t
    {
        None,
        // Addressed with coordinates from 0 to 1.
        Normalized2D,
        // Addressed in texels: the NV2A's linear formats.
        Texel2D,
        Cube,
        Volume
    };

    // Everything that changes the code of a fragment shader, and nothing else: the
    // combiners' constants, the fog color and the alpha reference are uniforms.
    struct FragmentShaderKey
    {
        // NV097_SET_COMBINER_CONTROL: stage count in bits 0 to 7, the mux's bit in 8,
        // separate constants per stage in 12 (factor 0) and 16 (factor 1).
        std::uint32_t CombinerControl = 0;
        std::array<std::uint32_t, CombinerStages> ColorInputs{};
        std::array<std::uint32_t, CombinerStages> ColorOutputs{};
        std::array<std::uint32_t, CombinerStages> AlphaInputs{};
        std::array<std::uint32_t, CombinerStages> AlphaOutputs{};
        std::uint32_t FinalInputs0 = 0;
        std::uint32_t FinalInputs1 = 0;
        // NV097_SET_SHADER_STAGE_PROGRAM: each stage's mode in 5 bits, the stage's
        // texture considered.
        std::uint32_t StageProgram = 0;
        // NV097_SET_SHADER_OTHER_STAGE_INPUT, NV097_SET_DOT_RGBMAPPING and
        // NV097_SET_SHADER_CLIP_PLANE_MODE.
        std::uint32_t OtherStageInput = 0;
        std::uint32_t DotMapping = 0;
        std::uint32_t ClipPlaneMode = 0;
        std::array<TextureKind, TextureStages> Textures{};
        // A bit per stage whose texels of alpha 0 are discarded.
        std::uint8_t AlphaKill = 0;
        // A bit per 2D stage that averages a box of taps for each, as TextureSpread says.
        std::uint8_t BoxTaps = 0;
        // Per 2D stage: the texture material it samples through, by its number; 0 for none.
        std::array<std::uint32_t, TextureStages> Materials{};
        // The alpha test's function, NV2A's 0 (never) to 7 (always), when enabled.
        bool AlphaTest = false;
        std::uint8_t AlphaFunction = 7;
        bool FlatShading = false;
        // Back faces take the back colors.
        bool TwoSidedLighting = false;

        friend bool operator==(const FragmentShaderKey&, const FragmentShaderKey&) = default;
    };

    // Writes how a stage samples through a texture material, in place of reading the
    // title's texture: the color the stage reads, from coordinates normalized to the
    // title's texture, the material's data texture bound to sampler as 2D, and its
    // parameters, MaterialParameters' vec4.
    using MaterialWriter = ShaderValue (*)(ShaderWriter& writer, ShaderWriter::ID sampler, ShaderValue coordinates, ShaderValue parameters);
    // The writer of the material of a number a key names; none where it has none.
    using MaterialLookup = std::function<MaterialWriter(std::uint32_t material)>;

    struct BRUNNER_API FragmentShaderKeyHash
    {
        std::size_t operator()(const FragmentShaderKey& key) const noexcept;
    };

    // A stage's mode, from StageProgram.
    constexpr std::uint32_t stageMode(std::uint32_t stageProgram, std::uint32_t stage) noexcept
    {
        return stageProgram >> (stage * 5) & 0x1F;
    }

    // Whether a stage mode samples its stage's texture.
    BRUNNER_API bool stageSamples(std::uint32_t mode) noexcept;

    // The mean of a box of taps of a 2D sampler around coordinates, as spread, a stage's
    // TextureSpread, lays them out.
    BRUNNER_API ShaderValue sampleBox(ShaderWriter& writer, ShaderWriter::ID sampler, ShaderValue coordinates, ShaderValue spread);

    // Translates the combiners and texture stages to a SPIR-V fragment shader that reads
    // the varyings of ShaderInterface.hpp and writes one color.
    // Stages whose material materials does not know read as transparent black.
    BRUNNER_API std::vector<std::uint32_t> translateFragmentShader(const FragmentShaderKey& key, const MaterialLookup& materials = {});

    // Whether a key samples through a texture material.
    constexpr bool usesMaterials(const FragmentShaderKey& key) noexcept
    {
        for (const std::uint32_t material : key.Materials)
        {
            if (material != 0)
            {
                return true;
            }
        }
        return false;
    }
}
