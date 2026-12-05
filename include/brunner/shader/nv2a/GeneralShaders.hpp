#pragma once

#include <brunner/Export.hpp>

#include <brunner/shader/nv2a/FragmentShaderTranslator.hpp>
#include <brunner/shader/nv2a/ShaderInterface.hpp>
#include <brunner/shader/nv2a/VertexShaderTranslator.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

// General shaders: one vertex shader that runs any vertex program or the fixed-function
// state, and one fragment shader that runs any combiner and texture stage setup, reading
// what a specialized shader has in its code from uniforms instead. They stand in for a
// draw's specialized shaders while those are still being built, so that no draw waits for
// them. They do what VertexShaderTranslator.cpp and FragmentShaderTranslator.cpp generate,
// operation for operation, and change with them.
namespace brunner::shader::nv2a
{
    // The vertex program slots of the NV2A.
    constexpr std::uint32_t VertexProgramSlots = 136;

    using UVec4 = std::array<std::uint32_t, 4>;

    // What a vertex shader key puts in code, as the general vertex shader reads it, after
    // VertexConstants in the same block.
    struct GeneralVertexData
    {
        // x: Program in bit 0, the fog function from bit 4, its source from bit 8 and the
        // texture matrices from bit 12. y: ArrayInputs. z: the instruction count. w: each
        // attribute's decode, two bits each.
        UVec4 Flags{};
        std::array<UVec4, VertexProgramSlots> Instructions{};

        static constexpr std::array<std::uint32_t, 2> Members = { 1, VertexProgramSlots };
    };

    static_assert(sizeof(GeneralVertexData) == (1 + VertexProgramSlots) * 16);

    // What a fragment shader key puts in code, as the general fragment shader reads it,
    // after FragmentConstants in the same block.
    struct GeneralFragmentData
    {
        // Per stage: color inputs, color outputs, alpha inputs, alpha outputs.
        std::array<UVec4, CombinerStages> Combiners{};
        // CombinerControl, FinalInputs0, FinalInputs1, StageProgram.
        UVec4 Control{};
        // OtherStageInput, DotMapping, ClipPlaneMode, and in w: AlphaKill in bits 0 to 7,
        // AlphaTest in 8, AlphaFunction from 9, TwoSidedLighting in 12, and each stage's
        // texture kind from bit 16, two bits each: none, normalized, in texels, other.
        UVec4 Stages{};

        static constexpr std::array<std::uint32_t, 3> Members = { CombinerStages, 1, 1 };
    };

    static_assert(sizeof(GeneralFragmentData) == (CombinerStages + 2) * 16);

    // What the general shaders still need in code: interpolation, and the dimension each
    // stage's texture is sampled with.
    struct GeneralVertexVariant
    {
        bool FlatShading = false;

        friend bool operator==(const GeneralVertexVariant&, const GeneralVertexVariant&) = default;
    };

    struct GeneralFragmentVariant
    {
        bool FlatShading = false;
        // 2D for no texture, normalized or in texels.
        std::array<TextureKind, TextureStages> Dimensions{};

        friend bool operator==(const GeneralFragmentVariant&, const GeneralFragmentVariant&) = default;
    };

    BRUNNER_API GeneralVertexVariant generalVariant(const VertexShaderKey& key) noexcept;
    BRUNNER_API GeneralFragmentVariant generalVariant(const FragmentShaderKey& key) noexcept;
    // The variant's number, for keeping one shader per variant.
    BRUNNER_API std::uint32_t variantIndex(const GeneralFragmentVariant& variant) noexcept;

    BRUNNER_API void fillGeneralData(const VertexShaderKey& key, GeneralVertexData& data) noexcept;
    BRUNNER_API void fillGeneralData(const FragmentShaderKey& key, GeneralFragmentData& data) noexcept;

    BRUNNER_API std::vector<std::uint32_t> writeGeneralVertexShader(const GeneralVertexVariant& variant);
    BRUNNER_API std::vector<std::uint32_t> writeGeneralFragmentShader(const GeneralFragmentVariant& variant);
}
