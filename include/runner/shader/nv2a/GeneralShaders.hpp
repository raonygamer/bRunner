#pragma once

#include <runner/Export.hpp>

#include <runner/shader/nv2a/FragmentShaderTranslator.hpp>
#include <runner/shader/nv2a/ShaderInterface.hpp>
#include <runner/shader/nv2a/VertexShaderTranslator.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

/// @file
/// Fallback shaders for draws whose specialized shaders are still being built. The general vertex shader
/// interprets a vertex program or fixed-function state, and the fragment shader interprets texture stages and
/// combiners. Both read their settings from uniforms. Keep their operations in sync with
/// VertexShaderTranslator.cpp and FragmentShaderTranslator.cpp.

namespace runner::shader::nv2a
{
    /// The vertex program slots of the NV2A.
    constexpr std::uint32_t VertexProgramSlots = 136;

    /// Four unsigned words occupying one std140 slot in a general shader's uniform block.
    using UVec4 = std::array<std::uint32_t, 4>;

    /// What a vertex shader key puts in code, as the general vertex shader reads it, after VertexConstants in the
    /// same block.
    struct GeneralVertexData
    {
        /// Packed vertex state for the general shader.
        ///
        /// The x word holds Program in bit 0, fog function from bit 4, fog source from bit 8 and texture matrices
        /// from bit 12. The y and z words hold ArrayInputs and the instruction count. The w word holds two decode
        /// bits per attribute.
        UVec4 Flags{};
        /// Raw instruction slots, of which only the count in Flags is read.
        std::array<UVec4, VertexProgramSlots> Instructions{};

        /// Lengths of the unsigned arrays appended after VertexConstants.
        static constexpr std::array<std::uint32_t, 2> Members = { 1, VertexProgramSlots };
    };

    static_assert(sizeof(GeneralVertexData) == (1 + VertexProgramSlots) * 16);

    /// What a fragment shader key puts in code, as the general fragment shader reads it, after FragmentConstants
    /// in the same block.
    struct GeneralFragmentData
    {
        /// Color inputs, color outputs, alpha inputs and alpha outputs in that order for each stage.
        std::array<UVec4, CombinerStages> Combiners{};
        /// CombinerControl, FinalInputs0, FinalInputs1, StageProgram.
        UVec4 Control{};
        /// Texture and alpha state read by the general fragment shader.
        ///
        /// The first three words hold OtherStageInput, DotMapping and ClipPlaneMode. The last holds AlphaKill in
        /// bits 0 to 7, AlphaTest in 8, AlphaFunction from 9 and TwoSidedLighting in 12. Two bits per stage from
        /// bit 16 distinguish absent, normalized, texel-addressed and other textures.
        UVec4 Stages{};

        /// Lengths of the unsigned arrays appended after FragmentConstants.
        static constexpr std::array<std::uint32_t, 3> Members = { CombinerStages, 1, 1 };
    };

    static_assert(sizeof(GeneralFragmentData) == (CombinerStages + 2) * 16);

    /// Interpolation mode compiled into a general vertex shader.
    struct GeneralVertexVariant
    {
        bool FlatShading = false; ///< Whether color outputs use flat interpolation.

        /// Compares the vertex interface requirements.
        ///
        /// @return True when both draws can use the same general vertex shader.
        friend bool operator==(const GeneralVertexVariant&, const GeneralVertexVariant&) = default;
    };

    /// Interpolation and sampler dimensions compiled into a general fragment shader.
    struct GeneralFragmentVariant
    {
        bool FlatShading = false; ///< Whether color inputs use flat interpolation.
        /// Sampler kind by stage, with a 2D sampler for absent, normalized and texel-addressed textures.
        std::array<TextureKind, TextureStages> Dimensions{};

        /// Compares fragment interface requirements.
        ///
        /// @return True when the interpolation and all stage dimensions match.
        friend bool operator==(const GeneralFragmentVariant&, const GeneralFragmentVariant&) = default;
    };

    /// Selects the general vertex shader for a draw.
    ///
    /// @param key State that would specialize the vertex shader.
    /// @return Variant matching the color interpolation mode.
    RUNNER_API GeneralVertexVariant GeneralVariant(const VertexShaderKey& key) noexcept;
    /// Selects the general fragment shader for a draw.
    ///
    /// @param key State that would specialize the fragment shader.
    /// @return Variant matching the color interpolation and sampler dimensions.
    RUNNER_API GeneralFragmentVariant GeneralVariant(const FragmentShaderKey& key) noexcept;
    /// Encodes a fragment variant for caching one shader per combination.
    ///
    /// @param variant Interpolation and sampler requirements.
    /// @return Flat shading in bit zero and two bits per texture stage above it.
    RUNNER_API std::uint32_t VariantIndex(const GeneralFragmentVariant& variant) noexcept;

    /// Packs vertex state for the fallback shader, copying at most VertexProgramSlots instructions.
    ///
    /// @param key Program or fixed-function state to interpret.
    /// @param data Destination for the flags and active instructions. Unused slots are left untouched.
    RUNNER_API void FillGeneralData(const VertexShaderKey& key, GeneralVertexData& data) noexcept;
    /// Packs the texture, combiner and alpha state for the fallback shader.
    ///
    /// @param key State to interpret with the selected sampler dimensions.
    /// @param data Destination for the uniform data following FragmentConstants.
    RUNNER_API void FillGeneralData(const FragmentShaderKey& key, GeneralFragmentData& data) noexcept;

    /// Builds the fallback that interprets vertex instructions or applies the fixed-function transform.
    ///
    /// @param variant Color interpolation required by the fragment stage.
    /// @return Vertex module in SPIR-V words.
    RUNNER_API std::vector<std::uint32_t> WriteGeneralVertexShader(const GeneralVertexVariant& variant);
    /// Builds the fallback that interprets texture stages and register combiners.
    ///
    /// @param variant Color interpolation and sampler types required by the draw.
    /// @return Fragment module in SPIR-V words.
    RUNNER_API std::vector<std::uint32_t> WriteGeneralFragmentShader(const GeneralFragmentVariant& variant);
}
