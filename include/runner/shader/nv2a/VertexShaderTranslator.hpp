#pragma once

#include <runner/Export.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace runner::shader::nv2a
{
    /// Four words of NV2A microcode forming one vertex program instruction.
    using VertexInstruction = std::array<std::uint32_t, 4>;

    /// The fog functions of NV097_SET_FOG_MODE, by what they compute.
    enum class FogFunction : std::uint8_t
    {
        None,                      ///< Use a factor of one regardless of distance.
        Linear,                    ///< Apply the linear bias and distance scale.
        Exponential,               ///< Use an exponential of the scaled fog distance.
        ExponentialSquared,        ///< Use exponential falloff in the square of the scaled distance.
        LinearAbsolute,            ///< Take the magnitude of the linear factor.
        ExponentialAbsolute,       ///< Take the magnitude of the exponential factor.
        ExponentialSquaredAbsolute ///< Take the magnitude of the squared-distance exponential factor.
    };

    /// Where the fixed-function pipeline takes its fog distance from (NV097_SET_FOG_GEN_MODE).
    enum class FogSource : std::uint8_t
    {
        SpecularAlpha,  ///< Alpha component of the specular color input.
        Radial,         ///< Length of the vertex's eye-space position.
        Planar,         ///< Signed distance from the eye-space fog plane.
        AbsolutePlanar, ///< Magnitude of the distance from the eye-space fog plane.
        FogCoordinate   ///< First component of the explicit fog attribute.
    };

    /// How an attribute's data reaches the vertex shader.
    enum class AttributeDecode : std::uint8_t
    {
        /// Floats, or normalized integers the vertex fetch converts.
        Plain,
        /// Ignore the fourth fetched component, which belongs to another attribute, and use one.
        ForceW1,
        /// NV2A CMP packs three signed normalized components as 11:11:10 in an unsigned word.
        Packed
    };

    /// State compiled into a specialized vertex shader. Constants and inline attribute values stay in uniforms.
    struct VertexShaderKey
    {
        /// A vertex program, rather than the fixed-function pipeline.
        bool Program = false;
        bool FlatShading = false;            ///< Whether color varyings use flat interpolation.
        FogFunction Fog = FogFunction::None; ///< Function applied to the distance in the fog output register.
        /// Source of fog distance in the fixed-function pipeline.
        FogSource FogFrom = FogSource::SpecularAlpha;
        /// One bit per texture stage applying a matrix in fixed-function mode.
        std::uint8_t TextureMatrices = 0;
        /// Set bits select array inputs. Other attributes read their inline values.
        std::uint16_t ArrayInputs = 0;
        std::array<AttributeDecode, 16> Decode{}; ///< Conversion required for each attribute supplied by an array.
        /// The program, from its start slot to its final instruction.
        std::vector<VertexInstruction> Instructions;

        /// Resets draw state and selects a program through its final instruction, reusing instruction storage.
        ///
        /// @param slots Instruction memory, separate from this key's storage.
        /// @param start First instruction slot. An invalid start selects an empty program.
        RUNNER_API void BeginProgram(std::span<const VertexInstruction> slots, std::uint32_t start);

        /// Compares all vertex state that determines shader code.
        ///
        /// @return True for matching instructions and input, transform and interpolation settings.
        friend bool operator==(const VertexShaderKey&, const VertexShaderKey&) = default;
    };

    /// Hashes vertex code and input layout for the specialized shader cache.
    struct RUNNER_API VertexShaderKeyHash
    {
        /// Combines the vertex settings, attribute conversions and raw program words.
        ///
        /// @param key Vertex state to look up.
        /// @return Hash of the specialization key, independent of uniform values.
        std::size_t operator()(const VertexShaderKey& key) const noexcept;
    };

    /// Determines which attributes a vertex shader can read.
    ///
    /// @param key Program or fixed-function state to inspect.
    /// @return Attribute mask that ArrayInputs and Decode need to cover.
    RUNNER_API std::uint16_t VertexShaderInputs(const VertexShaderKey& key);

    /// Copies a vertex program through the instruction marked final, or through the last slot if the marker is
    /// absent.
    ///
    /// @param slots Instruction memory in slot order.
    /// @param start First instruction slot.
    /// @return Owned program words, empty if @p start is out of range.
    RUNNER_API std::vector<VertexInstruction> VertexProgram(std::span<const VertexInstruction> slots, std::uint32_t start);

    /// Specializes a vertex program or fixed-function state for the shared varying layout in ShaderInterface.hpp.
    ///
    /// @param key Code and input layout to translate.
    /// @return Vertex module in SPIR-V words.
    RUNNER_API std::vector<std::uint32_t> TranslateVertexShader(const VertexShaderKey& key);
}
