#pragma once

#include <runner/Export.hpp>

#include <runner/render/RenderTypes.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

// The renderer abstraction's vocabulary for drawing: shaders, textures, pipelines and draw
// calls. As with RenderTypes.hpp, nothing here names a graphics API.
namespace runner::render
{
    /// Fixed shader resource locations shared by all pipelines.
    ///
    /// Texture and uniform sets are independent so uniforms can move every draw while texture bindings remain
    /// unchanged.
    namespace binding
    {
        constexpr std::uint32_t TextureSet = 0;           ///< Descriptor set containing the fragment stage's sampled textures.
        constexpr std::uint32_t UniformSet = 1;           ///< Descriptor set holding both stages' uniform blocks.
        constexpr std::uint32_t VertexUniforms = 0;       ///< Vertex block binding in UniformSet.
        constexpr std::uint32_t FragmentUniforms = 1;     ///< Fragment block binding in UniformSet.
        constexpr std::uint32_t FirstTexture = 2;         ///< Binding of the first sampler in the consecutive texture slots.
        constexpr std::uint32_t TextureSlots = 4;         ///< Number of texture slots exposed to each fragment shader.
        constexpr std::uint32_t MaxVertexAttributes = 16; ///< Capacity of both the attribute and vertex binding arrays.
    }

    /// Pipeline stage that executes a shader module.
    enum class ShaderStage : std::uint8_t
    {
        Vertex,  ///< Processes one vertex before primitive assembly.
        Fragment ///< Shades a rasterized fragment.
    };

    /// Identifier for a backend shader created from SPIR-V, the portable shader representation.
    struct ShaderHandle
    {
        std::uint32_t Value = 0; ///< Shader identifier, zero if absent.

        /// Tests whether a shader was specified.
        ///
        /// @return True for a nonzero identifier, independent of shader creation success.
        explicit operator bool() const noexcept
        {
            return Value != 0;
        }

        /// Compares shader identities.
        ///
        /// @return True if both handles contain the same identifier.
        friend bool operator==(const ShaderHandle&, const ShaderHandle&) = default;
    };

    /// Identifier for a sampled texture owned by the backend.
    struct TextureHandle
    {
        std::uint32_t Value = 0; ///< Texture identifier, zero if absent.

        /// Tests whether a texture was specified.
        ///
        /// @return True for a nonzero identifier, independent of texture allocation success.
        explicit operator bool() const noexcept
        {
            return Value != 0;
        }

        /// Compares texture identities.
        ///
        /// @return True if both handles contain the same identifier.
        friend bool operator==(const TextureHandle&, const TextureHandle&) = default;
    };

    /// Identifier for a backend vertex buffer kept in memory suited to GPU reads.
    struct BufferHandle
    {
        std::uint32_t Value = 0; ///< Buffer identifier, zero if absent.

        /// Tests whether the binding requests a buffer.
        ///
        /// @return True for a nonzero identifier, independent of buffer allocation success.
        explicit operator bool() const noexcept
        {
            return Value != 0;
        }

        /// Compares buffer identities.
        ///
        /// @return True if both handles contain the same identifier.
        friend bool operator==(const BufferHandle&, const BufferHandle&) = default;
    };

    /// Source of vertices for a single pipeline binding.
    struct VertexBufferRange
    {
        BufferHandle Buffer;      ///< Persistent vertex buffer, or zero to use DrawCall::Vertices.
        std::uint64_t Offset = 0; ///< Byte offset of the first vertex in the buffer.
    };

    /// Dimensionality of texture storage and shader sampling.
    enum class TextureType : std::uint8_t
    {
        Texture2D, ///< Single two-dimensional image per level.
        Cube,      ///< Six square faces uploaded as layers zero through five.
        Volume     ///< Three-dimensional image with depth slices at each level.
    };

    /// Shape, format and title identity of a sampled texture.
    struct TextureDescription
    {
        TextureType Type = TextureType::Texture2D; ///< Image shape used for uploads and sampling.
        Extent Size;                               ///< Width and height of mip level zero in texels.
        std::uint32_t Depth = 1;                   ///< Slice count of the base volume level, one for other types.
        std::uint32_t Levels = 1;                  ///< Number of mip levels including the base image.
        /// BGRA8 or a compressed format if Capabilities::BlockCompression is available.
        Format PixelFormat = Format::BGRA8;
        std::uint32_t TitleAddress = 0; ///< Address of the corresponding texture data in title memory for diagnostics.
    };

    /// Attribute storage and conversion to shader inputs, floating point except for UInt32.
    enum class VertexComponent : std::uint8_t
    {
        Float32,    ///< Native 32-bit floating-point components.
        UNorm8,     ///< Unsigned bytes normalized to [0, 1].
        UNorm8BGRA, ///< Four normalized bytes ordered blue, green, red, alpha as in D3DCOLOR.
        SNorm16,    ///< Signed 16-bit components normalized to [-1, 1].
        SInt16,     ///< Signed 16-bit components converted to floating point without normalization.
        UInt32      ///< Unsigned 32-bit components passed to the shader as integers.
    };

    /// Layout of a single attribute value.
    struct VertexFormat
    {
        VertexComponent Type = VertexComponent::Float32; ///< Encoding of each stored component.
        std::uint8_t Count = 4;                          ///< Component count from one to four, always four for UNorm8BGRA.

        /// Compares attribute encodings.
        ///
        /// @return True for equal component types and counts.
        friend bool operator==(const VertexFormat&, const VertexFormat&) = default;
    };

    /// Maps one field in a stream of vertices to a shader input.
    struct VertexAttribute
    {
        std::uint8_t Location = 0; ///< Vertex shader input location.
        std::uint8_t Binding = 0;  ///< Index of the vertex stream containing the field.
        VertexFormat Format;       ///< Component encoding read by the input.
        std::uint32_t Offset = 0;  ///< Byte offset of the field within a vertex.

        /// Compares shader input mappings.
        ///
        /// @return True when location, binding, encoding and offset match.
        friend bool operator==(const VertexAttribute&, const VertexAttribute&) = default;
    };

    /// Layout of successive vertices in a single input stream.
    struct VertexBinding
    {
        std::uint32_t Stride = 0; ///< Byte distance between vertices, zero to reuse the same value.

        /// Compares stream layouts.
        ///
        /// @return True for equal strides.
        friend bool operator==(const VertexBinding&, const VertexBinding&) = default;
    };

    /// How consecutive vertex or index entries form primitives.
    enum class Topology : std::uint8_t
    {
        Points,        ///< One point per entry.
        Lines,         ///< Independent pairs of endpoints.
        LineStrip,     ///< Consecutive segments sharing endpoints.
        Triangles,     ///< Independent triples of vertices.
        TriangleStrip, ///< Each new vertex after the first two completes a triangle with alternating winding.
        TriangleFan    ///< Each new triangle shares the first vertex and the preceding edge endpoint.
    };

    /// Per-component multiplier applied before combining fragment and target values.
    enum class BlendFactor : std::uint8_t
    {
        Zero,                    ///< Suppresses the contribution.
        One,                     ///< Leaves the contribution unchanged.
        SourceColor,             ///< Incoming colour components.
        InverseSourceColor,      ///< One minus each incoming colour component.
        SourceAlpha,             ///< Incoming alpha replicated across channels.
        InverseSourceAlpha,      ///< One minus incoming alpha.
        DestinationAlpha,        ///< Stored alpha replicated across channels.
        InverseDestinationAlpha, ///< One minus stored alpha.
        DestinationColor,        ///< Stored colour components.
        InverseDestinationColor, ///< One minus each stored colour component.
        SourceAlphaSaturate,     ///< Smaller of source alpha and one minus destination alpha for RGB, one for alpha.
        ConstantColor,           ///< Components of DrawState::BlendConstant.
        InverseConstantColor,    ///< One minus each constant component.
        ConstantAlpha,           ///< Alpha of DrawState::BlendConstant replicated across channels.
        InverseConstantAlpha     ///< One minus constant alpha.
    };

    /// Rule for combining incoming and stored colour or alpha.
    enum class BlendOperation : std::uint8_t
    {
        Add,             ///< Sum of weighted source and destination.
        Subtract,        ///< Weighted source minus weighted destination.
        ReverseSubtract, ///< Weighted destination minus weighted source.
        Minimum,         ///< Smaller unweighted component.
        Maximum          ///< Larger unweighted component.
    };

    /// Test of incoming depth against stored depth or masked reference against masked stencil.
    enum class CompareOperation : std::uint8_t
    {
        Never,        ///< Rejects every comparison.
        Less,         ///< Requires the first operand to be smaller.
        Equal,        ///< Requires both operands to match.
        LessEqual,    ///< Accepts a smaller or equal first operand.
        Greater,      ///< Requires the first operand to be larger.
        NotEqual,     ///< Requires different operands.
        GreaterEqual, ///< Accepts a larger or equal first operand.
        Always        ///< Accepts every comparison.
    };

    /// Update to a stencil sample selected by the depth and stencil test results.
    enum class StencilOperation : std::uint8_t
    {
        Keep,           ///< Preserves the stored value.
        Zero,           ///< Clears the selected stencil bits.
        Replace,        ///< Writes the reference value.
        IncrementClamp, ///< Adds one up to the maximum value.
        DecrementClamp, ///< Subtracts one down to zero.
        Invert,         ///< Complements every bit.
        IncrementWrap,  ///< Adds one, wrapping from maximum to zero.
        DecrementWrap   ///< Subtracts one, wrapping from zero to maximum.
    };

    /// Polygon faces discarded before shading.
    enum class CullMode : std::uint8_t
    {
        None,        ///< Keeps both face orientations.
        Front,       ///< Discards front-facing polygons.
        Back,        ///< Discards back-facing polygons.
        FrontAndBack ///< Discards all polygons.
    };

    /// Winding treated as front-facing in target pixels with Y increasing downwards.
    enum class FrontFace : std::uint8_t
    {
        Clockwise,       ///< Clockwise screen order faces the viewer.
        CounterClockwise ///< Counterclockwise screen order faces the viewer.
    };

    /// Pipeline colour blending and channel write controls.
    struct BlendState
    {
        bool Enable = false;                                 ///< Whether to combine fragment output with the target colour.
        BlendFactor SourceColor = BlendFactor::One;          ///< Multiplier on incoming RGB.
        BlendFactor DestinationColor = BlendFactor::Zero;    ///< Multiplier on stored RGB.
        BlendFactor SourceAlpha = BlendFactor::One;          ///< Multiplier on incoming alpha.
        BlendFactor DestinationAlpha = BlendFactor::Zero;    ///< Multiplier on stored alpha.
        BlendOperation ColorOperation = BlendOperation::Add; ///< Rule for combining the RGB contributions.
        BlendOperation AlphaOperation = BlendOperation::Add; ///< Rule for combining the alpha contributions.
        /// Bits zero through three enable writes to red, green, blue and alpha respectively.
        std::uint8_t WriteMask = 0xF;

        /// Compares blend configurations.
        ///
        /// @return True if all factors, operations, enables and channel masks agree.
        friend bool operator==(const BlendState&, const BlendState&) = default;
    };

    /// Shader, input, blending and attachment state used as the backend pipeline cache key.
    struct PipelineDescription
    {
        ShaderHandle VertexShader;                        ///< Program producing positions and interpolants.
        ShaderHandle FragmentShader;                      ///< Program producing the per-fragment output.
        Topology PrimitiveTopology = Topology::Triangles; ///< Primitive assembly rule for the draw.
        std::uint8_t AttributeCount = 0;                  ///< Number of valid entries at the start of Attributes.
        std::uint8_t BindingCount = 0;                    ///< Number of valid entries at the start of Bindings.
        /// Input mappings up to AttributeCount.
        std::array<VertexAttribute, binding::MaxVertexAttributes> Attributes{};
        /// Stream layouts indexed by VertexAttribute::Binding.
        std::array<VertexBinding, binding::MaxVertexAttributes> Bindings{};
        BlendState Blend;                     ///< Channel write and compositing rules.
        Format ColorFormat = Format::Unknown; ///< Format of the pass colour target, Unknown if absent.
        Format DepthFormat = Format::Unknown; ///< Format of the pass depth target, Unknown if absent.
        std::uint8_t Samples = 1;             ///< Raster sample count of the active attachments.
        /// Format of the pass material target. The backend matches it to the pass, as it does Samples.
        Format MaterialFormat = Format::Unknown;
        /// Bits zero through three enable writes to the material target's channels. Zero leaves it unchanged, so a
        /// program without a second output can draw in a pass that has one.
        std::uint8_t MaterialWriteMask = 0;

        /// Compares pipeline cache keys.
        ///
        /// @return True if all fields match, including unused entries in the fixed arrays.
        friend bool operator==(const PipelineDescription&, const PipelineDescription&) = default;
    };

    /// Hashes the active pipeline fields for backend cache lookup.
    ///
    /// @param description Pipeline with valid attribute and binding counts.
    /// @return FNV-1a hash excluding array entries beyond those counts. Compare keys to resolve collisions.
    RUNNER_API std::size_t HashOf(const PipelineDescription& description) noexcept;

    /// Dynamic stencil test and update rules shared by both face orientations.
    struct StencilState
    {
        bool Enable = false;                                 ///< Whether fragments must pass the stencil test.
        StencilOperation Fail = StencilOperation::Keep;      ///< Update when the stencil test fails.
        StencilOperation DepthFail = StencilOperation::Keep; ///< Update when stencil passes but depth fails.
        StencilOperation Pass = StencilOperation::Keep;      ///< Update when all enabled tests pass.
        CompareOperation Compare = CompareOperation::Always; ///< Comparison of masked reference and stencil values.
        std::uint8_t Reference = 0;                          ///< Operand for the test and replacement value for StencilOperation::Replace.
        std::uint8_t CompareMask = 0xFF;                     ///< Bits included in both operands of the comparison.
        std::uint8_t WriteMask = 0xFF;                       ///< Stencil bits an update may change.
    };

    /// Per-draw state that can change without compiling another pipeline.
    struct DrawState
    {
        bool DepthTest = false;  ///< Whether to compare fragment depth with stored depth.
        bool DepthWrite = false; ///< Whether passing depth samples can update the target.
        /// Relation required for the incoming depth to pass.
        CompareOperation DepthCompare = CompareOperation::LessEqual;
        StencilState Stencil;                          ///< Stencil comparison, masks and update operations.
        CullMode Cull = CullMode::None;                ///< Faces to discard during rasterization.
        FrontFace Front = FrontFace::CounterClockwise; ///< Winding used to classify front-facing triangles.
        bool DepthBias = false;                        ///< Enables constant and slope-scaled depth offsets.
        float DepthBiasConstant = 0.0f;                ///< Fixed offset factor in depth buffer units.
        float DepthBiasSlope = 0.0f;                   ///< Multiplier on the primitive's depth slope.
        /// RGBA values used by constant blend factors.
        std::array<float, 4> BlendConstant{};
        Rect Viewport;       ///< Target pixel rectangle to which clip space is mapped.
        float OffsetX = 0.f; ///< Subpixel displacement of the viewport in pixels.
        float OffsetY = 0.f; ///< Subpixel displacement of the viewport in pixels.
        Rect Scissor;        ///< Target pixel rectangle that limits fragment writes.
    };

    /// Rule for sampling texels within one mip level.
    enum class Filter : std::uint8_t
    {
        Nearest, ///< Uses the closest texel.
        Linear   ///< Interpolates neighbouring texels.
    };

    /// Rule for selecting between texture levels.
    enum class MipmapMode : std::uint8_t
    {
        None,    ///< Uses only the base level.
        Nearest, ///< Chooses the closest mip level.
        Linear   ///< Interpolates the two surrounding mip levels.
    };

    /// Handling of coordinates outside a texture's normalized extent.
    enum class AddressMode : std::uint8_t
    {
        Repeat,         ///< Tiles the texture in each unit interval.
        MirroredRepeat, ///< Reverses the coordinate in alternating tiles.
        ClampToEdge,    ///< Extends the outermost texels.
        ClampToBorder   ///< Uses the selected border colour outside the image.
    };

    /// Filtering, level selection and coordinate handling for one texture slot.
    struct SamplerDescription
    {
        Filter Minify = Filter::Linear;       ///< Texel filter when shrinking the image.
        Filter Magnify = Filter::Linear;      ///< Texel filter when enlarging the image.
        MipmapMode Mipmap = MipmapMode::None; ///< Method of selecting or combining mip levels.
        AddressMode U = AddressMode::Repeat;  ///< Addressing along the texture width.
        AddressMode V = AddressMode::Repeat;  ///< Addressing along the texture height.
        AddressMode W = AddressMode::Repeat;  ///< Addressing along the volume depth.
        float LevelBias = 0.0f;               ///< Offset added to the computed level of detail.
        std::uint8_t Anisotropy = 1;          ///< Maximum filter ratio requested, one for isotropic.
        bool WhiteBorder = false;             ///< Selects opaque white when true, transparent black otherwise.

        /// Compares reusable sampler settings.
        ///
        /// @return True if filtering, addressing, bias and border colour all agree.
        friend bool operator==(const SamplerDescription&, const SamplerDescription&) = default;
    };

    /// Source for one shader slot, reading transparent black if left empty.
    struct TextureBinding
    {
        TextureHandle Texture;      ///< Uploaded texture to sample, taking precedence over Target.
        TargetHandle Target;        ///< Two-dimensional render target to sample when Texture is absent.
        SamplerDescription Sampler; ///< Filtering and addressing for this slot.
        /// Shape expected by the shader, needed even when binding an empty slot.
        TextureType Type = TextureType::Texture2D;
        /// A nonzero group permits Vulkan to reuse the first feedback read of this attachment within the pass.
        /// A different group or an ordinary feedback read replaces the snapshot. Zero requests the latest pixels.
        std::uint8_t Snapshot = 0;
    };

    /// Contents of one stage's uniform block for this draw.
    ///
    /// @note A consecutive draw may reuse a copy for a matching nonzero version and size. Change the version
    ///       whenever the contents change or use zero to disable reuse.
    struct UniformData
    {
        std::span<const std::byte> Bytes; ///< Block in the layout read by the shader.
        std::uint64_t Version = 0;        ///< Content identifier for successive draws, zero for unversioned data.
    };

    /// All inputs to one draw inside a pass.
    ///
    /// @note Referenced byte ranges must remain valid through Renderer::Draw(). Resource handles must refer to
    ///       objects created before this draw and destroyed after it in recording order.
    struct DrawCall
    {
        PipelineDescription Pipeline; ///< Specialized pipeline whose attachment formats must match the pass.
        DrawState State;              ///< Dynamic rasterization, tests and write settings.
        /// Per-binding streams copied while recording unless that binding uses a buffer.
        std::array<std::span<const std::byte>, binding::MaxVertexAttributes> Vertices{};
        /// Optional persistent ranges taking precedence over the corresponding Vertices spans.
        std::array<VertexBufferRange, binding::MaxVertexAttributes> VertexBuffers{};
        std::span<const std::byte> Indices; ///< Packed indices, empty for sequential vertices.
        bool WideIndices = false;           ///< True for 32-bit indices and false for 16-bit indices.
        std::uint32_t Count = 0;            ///< Number of indices, or vertices when Indices is empty.
        UniformData VertexUniforms;         ///< Constants for vertex processing.
        UniformData FragmentUniforms;       ///< Constants for fragment shading.
        /// Resources and samplers indexed from binding::FirstTexture.
        std::array<TextureBinding, binding::TextureSlots> Textures{};
        /// Interim pipeline used while Pipeline builds if Capabilities::FallbackShaders is available.
        ///
        /// Supply both fallback stages or the draw waits for Pipeline. The fallback uses the same vertex
        /// bindings, with additional empty bindings reading zeros.
        PipelineDescription Fallback;
        /// Extra bytes appended to vertex uniforms only for the fallback.
        std::span<const std::byte> FallbackVertexData;
        /// Extra bytes appended to fragment uniforms only for the fallback.
        std::span<const std::byte> FallbackFragmentData;
    };
}
