#pragma once

#include <runner/Export.hpp>

#include <runner/shader/nv2a/ShaderInterface.hpp>
#include <runner/shader/spirv/ShaderWriter.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace runner::shader::nv2a
{
    /// What a texture stage samples, as far as the shader's code is concerned.
    enum class TextureKind : std::uint8_t
    {
        None, ///< No bound image, leaving sampling to return opaque black.
        /// Addressed with coordinates from 0 to 1.
        Normalized2D,
        /// Addresses linear NV2A formats in texel units.
        Texel2D,
        Cube,  ///< Cube map addressed by a direction.
        Volume ///< Three-dimensional image addressed by three coordinates.
    };

    /// State compiled into a specialized fragment shader. Combiner constants, fog color and alpha reference stay
    /// in uniforms.
    struct FragmentShaderKey
    {
        /// NV097_SET_COMBINER_CONTROL holds the stage count in bits 0 to 7 and the mux selector in bit 8. Bits 12
        /// and 16 select separate constants per stage for factors zero and one.
        std::uint32_t CombinerControl = 0;
        std::array<std::uint32_t, CombinerStages> ColorInputs{}; ///< Packed A through D sources for each RGB portion.
        /// RGB destinations, operations, scale and bias by stage.
        std::array<std::uint32_t, CombinerStages> ColorOutputs{};
        std::array<std::uint32_t, CombinerStages> AlphaInputs{}; ///< Packed A through D sources for each alpha portion.
        /// Alpha destinations, operations, scale and bias by stage.
        std::array<std::uint32_t, CombinerStages> AlphaOutputs{};
        std::uint32_t FinalInputs0 = 0; ///< Packed A through D sources of the final combiner.
        std::uint32_t FinalInputs1 = 0; ///< Final combiner E, F and G sources and sum controls.
        /// NV097_SET_SHADER_STAGE_PROGRAM packs five bits per stage after accounting for its texture.
        std::uint32_t StageProgram = 0;
        /// Earlier texture registers selected by NV097_SET_SHADER_OTHER_STAGE_INPUT.
        std::uint32_t OtherStageInput = 0;
        std::uint32_t DotMapping = 0;    ///< NV097_SET_DOT_RGBMAPPING conversion for each dot product.
        std::uint32_t ClipPlaneMode = 0; ///< NV097_SET_SHADER_CLIP_PLANE_MODE sign test per coordinate.
        /// Sampler dimensions and coordinate conventions by texture stage.
        std::array<TextureKind, TextureStages> Textures{};
        /// A bit per stage whose texels of alpha 0 are discarded.
        std::uint8_t AlphaKill = 0;
        /// A bit per 2D stage that averages a box of taps for each, as TextureSpread says.
        std::uint8_t BoxTaps = 0;
        /// Material number for each 2D stage, zero for an ordinary texture lookup.
        std::array<std::uint32_t, TextureStages> Materials{};
        /// Whether to compare the final alpha against the uniform reference.
        bool AlphaTest = false;
        std::uint8_t AlphaFunction = 7; ///< NV2A alpha comparison from 0 (never) to 7 (always).
        bool FlatShading = false;       ///< Whether color varyings use flat interpolation.
        /// Back faces take the back colors.
        bool TwoSidedLighting = false;

        /// Compares the state compiled into the fragment shader.
        ///
        /// @return True when all combiner, texture, material and shading settings agree.
        friend bool operator==(const FragmentShaderKey&, const FragmentShaderKey&) = default;
    };

    /// Emits the lookup for a 2D stage using a texture material.
    ///
    /// @param writer Writer for the fragment module.
    /// @param sampler Bound 2D sampler holding the material's data texture.
    /// @param coordinates Coordinates normalized to the title's texture.
    /// @param parameters Stage's vec4 from MaterialParameters.
    /// @return Color the stage reads in place of the title texture.
    using MaterialWriter = ShaderValue (*)(ShaderWriter& writer, ShaderWriter::ID sampler, ShaderValue coordinates, ShaderValue parameters);
    /// Resolves a material number to the code generator used during translation.
    ///
    /// @param material Nonzero number from the fragment key.
    /// @return Writer for the requested material, or null when unknown.
    using MaterialLookup = std::function<MaterialWriter(std::uint32_t material)>;

    /// Hashes fragment state for the specialized shader cache.
    struct RUNNER_API FragmentShaderKeyHash
    {
        /// Hashes combiner settings, texture state, material numbers and test modes.
        ///
        /// @param key Fragment state to look up.
        /// @return Hash of the specialization key, independent of uniform values.
        std::size_t operator()(const FragmentShaderKey& key) const noexcept;
    };

    /// Extracts a single texture stage's operation.
    ///
    /// @param stageProgram NV097_SET_SHADER_STAGE_PROGRAM value after accounting for bound textures.
    /// @param stage Zero-based texture stage below TextureStages.
    /// @return Five-bit mode for the selected stage.
    constexpr std::uint32_t GetStageMode(std::uint32_t stageProgram, std::uint32_t stage) noexcept
    {
        return stageProgram >> (stage * 5) & 0x1F;
    }

    /// Classifies texture modes for sampling and alpha kill.
    ///
    /// @param mode Five-bit value from GetStageMode.
    /// @return False for disabled, pass-through, clip and dot-only modes, true otherwise.
    RUNNER_API bool StageSamples(std::uint32_t mode) noexcept;

    /// Emits a square grid of 2D samples centered on the requested coordinates.
    ///
    /// @param writer Writer for the fragment module.
    /// @param sampler Bound 2D sampler.
    /// @param coordinates Normalized center of the box.
    /// @param spread TextureSpread with normalized step in xy and a positive integral tap count per axis in z.
    /// @return Mean of all tap colors.
    RUNNER_API ShaderValue SampleBox(ShaderWriter& writer, ShaderWriter::ID sampler, ShaderValue coordinates, ShaderValue spread);

    /// Specializes texture stages and combiners for the varyings of ShaderInterface.hpp and one color output.
    ///
    /// @param key Fragment state to translate.
    /// @param materials Resolves material numbers during translation. Unresolved materials read as transparent
    ///        black.
    /// @return Fragment module in SPIR-V words.
    RUNNER_API std::vector<std::uint32_t> TranslateFragmentShader(const FragmentShaderKey& key, const MaterialLookup& materials = {});

    /// Tests whether fragment translation needs a material lookup.
    ///
    /// @param key Fragment settings for the draw.
    /// @return True if any stage has a nonzero material number.
    constexpr bool UsesMaterials(const FragmentShaderKey& key) noexcept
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
