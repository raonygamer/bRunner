#include <runner/nv2a/GPU.hpp>

#include <runner/Log.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <optional>

/// @file
/// Gathers primitive vertices from methods and translates Kelvin state into renderer draw calls.
namespace runner::nv2a
{
    namespace
    {
        /// Vertex shader conversion required after a renderer attribute fetch.
        using shader::nv2a::AttributeDecode;
        /// Vertex fog falloff encoded in the shader key.
        using shader::nv2a::FogFunction;
        /// Source of the fog coordinate for fixed-function geometry.
        using shader::nv2a::FogSource;
        /// Draw state selecting specialized fragment code.
        using shader::nv2a::FragmentShaderKey;
        /// Sampler dimension and coordinate interpretation selected for each texture stage.
        using shader::nv2a::TextureKind;
        /// Four floats in shader constant order.
        using shader::nv2a::Vec4;
        /// Program and input state selecting specialized vertex code.
        using shader::nv2a::VertexShaderKey;

        /// Base of the contiguous title memory window addressed by DMA offsets.
        constexpr bjit::guest::Address PhysicalWindow = 0x80000000;
        /// Size of the DMA-accessible physical window in bytes.
        constexpr std::uint32_t PhysicalSize = 128u << 20;
        /// Bytes of an immediate vertex containing every current inline attribute.
        constexpr std::uint32_t ImmediateStride = kelvin::Attributes * sizeof(Kelvin::Vector);

        /// Component encodings in NV097_SET_VERTEX_DATA_ARRAY_FORMAT.
        enum ArrayType : std::uint32_t
        {
            UnsignedByteD3D = 0,   ///< Normalized packed bytes fetched in BGRA order.
            Short = 1,             ///< Normalized signed 16-bit components.
            Float = 2,             ///< Individual 32-bit floating-point components.
            UnsignedByteOGL = 4,   ///< Normalized unsigned bytes in attribute order.
            ShortUnnormalized = 5, ///< Signed 16-bit values used without normalization.
            Compressed = 6         ///< Packed normal in one word decoded by the vertex shader.
        };

        /// Renderer fetch and shader decoding rules for one title vertex array.
        struct AttributeLayout
        {
            bool Enabled = false;        ///< True for a nonzero component count and a recognized encoding.
            render::VertexFormat Format; ///< Renderer component type and width, possibly widened for the host.
            /// Shader conversion needed to recover the title's components.
            AttributeDecode Decode = AttributeDecode::Plain;
            /// Bytes occupied by this attribute in a packed vertex.
            std::uint32_t Bytes = 0;
            /// Bytes fetched, including any fourth component added for a three-component array.
            std::uint32_t ReadBytes = 0;
            std::uint32_t Stride = 0;         ///< Byte distance between successive array elements.
            bjit::guest::Address Address = 0; ///< Address of the first element in the physical mapping.
        };

        /// Decodes a Kelvin vertex array descriptor into the renderer fetch layout.
        ///
        /// Filling the destination in place avoids a wider return-value load that the processor cannot forward
        /// from the individual stores.
        ///
        /// @param kelvin Current vertex format and address methods.
        /// @param attribute Attribute slot in the Kelvin state.
        /// @param layout Destination reset to a disabled array for zero components or an unsupported type.
        void ReadAttributeLayout(const Kelvin& kelvin, std::uint32_t attribute, AttributeLayout& layout)
        {
            const std::uint32_t format = kelvin.Value(kelvin::SetVertexDataArrayFormat + attribute * 4);
            const std::uint32_t components = format >> 4 & 0xF;
            layout = {};
            if (components == 0)
            {
                return;
            }
            layout.Enabled = true;
            layout.Stride = format >> 8;
            layout.Address = PhysicalWindow + (kelvin.Value(kelvin::SetVertexDataArrayOffset + attribute * 4) & 0x7FFFFFFF);
            // Three 8 or 16-bit components are read as four, with w forced to 1, as not
            // every device fetches three.
            const auto widen = [&](render::VertexComponent type, std::uint32_t componentBytes)
            {
                layout.Bytes = components * componentBytes;
                if (components == 3)
                {
                    layout.Format = { type, 4 };
                    layout.Decode = AttributeDecode::ForceW1;
                    layout.ReadBytes = 4 * componentBytes;
                }
                else
                {
                    layout.Format = { type, static_cast<std::uint8_t>(components) };
                    layout.ReadBytes = layout.Bytes;
                }
            };
            switch (format & 0xF)
            {
            case UnsignedByteD3D:
                layout.Format = { render::VertexComponent::UNorm8BGRA, 4 };
                layout.Bytes = components;
                layout.ReadBytes = 4;
                layout.Decode = components == 4 ? AttributeDecode::Plain : AttributeDecode::ForceW1;
                break;
            case UnsignedByteOGL:
                widen(render::VertexComponent::UNorm8, 1);
                break;
            case Short:
                widen(render::VertexComponent::SNorm16, 2);
                break;
            case ShortUnnormalized:
                widen(render::VertexComponent::SInt16, 2);
                break;
            case Float:
                layout.Format = { render::VertexComponent::Float32, static_cast<std::uint8_t>(components) };
                layout.Bytes = components * 4;
                layout.ReadBytes = layout.Bytes;
                break;
            case Compressed:
                layout.Format = { render::VertexComponent::UInt32, 1 };
                layout.Decode = AttributeDecode::Packed;
                layout.Bytes = 4;
                layout.ReadBytes = 4;
                break;
            default:
                layout.Enabled = false;
                break;
            }
        }

        /// Derives the fallback pipeline from the draw's state and supplies all inline or fetched inputs as
        /// floats.
        ///
        /// @param call Draw receiving the general pipeline and borrowed shader data.
        /// @param vertex General vertex shader and parameter bytes.
        /// @param fragment General fragment shader and parameter bytes.
        void FillFallback(render::DrawCall& call, const ShaderCache::Shaders& vertex, const ShaderCache::Shaders& fragment)
        {
            render::PipelineDescription& fallback = call.Fallback;
            fallback = call.Pipeline;
            fallback.VertexShader = vertex.General;
            fallback.FragmentShader = fragment.General;
            std::uint32_t provided = 0;
            for (std::uint32_t i = 0; i < fallback.AttributeCount; i++)
            {
                render::VertexAttribute& attribute = fallback.Attributes[i];
                // Packed normals reach the general shader as a float's bits.
                if (attribute.Format.Type == render::VertexComponent::UInt32)
                {
                    attribute.Format.Type = render::VertexComponent::Float32;
                }
                provided |= 1u << attribute.Location;
            }
            // The inputs the draw does not supply read a byte of its first binding, or of
            // one of zeros; the general shader takes their inline values instead.
            if (fallback.BindingCount == 0)
            {
                fallback.Bindings[fallback.BindingCount++] = { 0 };
            }
            for (std::uint32_t location = 0; location < kelvin::Attributes; location++)
            {
                if (!(provided >> location & 1))
                {
                    fallback.Attributes[fallback.AttributeCount++] = { static_cast<std::uint8_t>(location), 0, { render::VertexComponent::UNorm8, 1 }, 0 };
                }
            }
            call.FallbackVertexData = vertex.GeneralData;
            call.FallbackFragmentData = fragment.GeneralData;
        }

        /// Maps a complete physical memory range for a vertex read.
        ///
        /// @param address First title byte to read.
        /// @param bytes Requested byte count.
        /// @return Borrowed pointer into title memory, or null if the range extends outside the window.
        const std::byte* Physical(bjit::guest::Address address, std::size_t bytes)
        {
            if (address < PhysicalWindow || address - PhysicalWindow + bytes > PhysicalSize)
            {
                return nullptr;
            }
            return bjit::guest::ToPointer<const std::byte>(address);
        }

        /// Decodes a source or destination blend multiplier.
        ///
        /// @param value Kelvin blend factor code.
        /// @return Renderer factor, defaulting to One for unknown values.
        render::BlendFactor BlendFactor(std::uint32_t value)
        {
            using enum render::BlendFactor;
            switch (value)
            {
            case 0x0000:
                return Zero;
            case 0x0001:
                return One;
            case 0x0300:
                return SourceColor;
            case 0x0301:
                return InverseSourceColor;
            case 0x0302:
                return SourceAlpha;
            case 0x0303:
                return InverseSourceAlpha;
            case 0x0304:
                return DestinationAlpha;
            case 0x0305:
                return InverseDestinationAlpha;
            case 0x0306:
                return DestinationColor;
            case 0x0307:
                return InverseDestinationColor;
            case 0x0308:
                return SourceAlphaSaturate;
            case 0x8001:
                return ConstantColor;
            case 0x8002:
                return InverseConstantColor;
            case 0x8003:
                return ConstantAlpha;
            case 0x8004:
                return InverseConstantAlpha;
            default:
                return One;
            }
        }

        /// Translates the operation that combines source and destination colors.
        ///
        /// @param value Kelvin blend equation code.
        /// @return Renderer operation, defaulting to addition.
        render::BlendOperation BlendOperation(std::uint32_t value)
        {
            switch (value)
            {
            case 0x800A:
                return render::BlendOperation::Subtract;
            case 0x800B:
            case 0xF005:
                return render::BlendOperation::ReverseSubtract;
            case 0x8007:
                return render::BlendOperation::Minimum;
            case 0x8008:
                return render::BlendOperation::Maximum;
            default:
                return render::BlendOperation::Add;
            }
        }

        /// Maps a GL comparison code by its low three bits.
        ///
        /// @param value Code from 0x200 through 0x207.
        /// @return Corresponding renderer comparison from Never through Always.
        render::CompareOperation CompareOperation(std::uint32_t value)
        {
            return static_cast<render::CompareOperation>(value & 7);
        }

        /// Decodes the operation performed on a stencil outcome.
        ///
        /// @param value Kelvin stencil operation code.
        /// @return Renderer operation, keeping the current value for an unknown code.
        render::StencilOperation StencilOperation(std::uint32_t value)
        {
            using enum render::StencilOperation;
            switch (value)
            {
            case 0x0000:
                return Zero;
            case 0x1E01:
                return Replace;
            case 0x1E02:
                return IncrementClamp;
            case 0x1E03:
                return DecrementClamp;
            case 0x150A:
                return Invert;
            case 0x8507:
                return IncrementWrap;
            case 0x8508:
                return DecrementWrap;
            default:
                return Keep;
            }
        }

        /// Unpacks a title A8R8G8B8 color into shader components.
        ///
        /// @param value Packed title color.
        /// @return Red, green, blue and alpha normalized to the unit interval.
        Vec4 ColorOf(std::uint32_t value)
        {
            return {
                static_cast<float>(value >> 16 & 0xFF) / 255.0f,
                static_cast<float>(value >> 8 & 0xFF) / 255.0f,
                static_cast<float>(value & 0xFF) / 255.0f,
                static_cast<float>(value >> 24) / 255.0f,
            };
        }

        /// Translates one texture coordinate's wrap mode.
        ///
        /// @param value Four-bit Kelvin address mode.
        /// @return Renderer address mode, defaulting to repeat.
        render::AddressMode AddressMode(std::uint32_t value)
        {
            switch (value)
            {
            case 2:
                return render::AddressMode::MirroredRepeat;
            case 3:
            case 5:
                return render::AddressMode::ClampToEdge;
            case 4:
                return render::AddressMode::ClampToBorder;
            default:
                return render::AddressMode::Repeat;
            }
        }

        /// Combines stage filtering, addressing, signed level bias and border color into a sampler.
        ///
        /// @param kelvin Current texture method state.
        /// @param stage Texture stage index.
        /// @param levels Number of available levels including the base image.
        /// @return Renderer sampler using mip filtering only when the texture and filter permit it.
        render::SamplerDescription SamplerOf(const Kelvin& kelvin, std::uint32_t stage, std::uint32_t levels)
        {
            const std::uint32_t base = stage * kelvin::TextureStride;
            const std::uint32_t address = kelvin.Value(kelvin::SetTextureAddress + base);
            const std::uint32_t filter = kelvin.Value(kelvin::SetTextureFilter + base);
            const std::uint32_t border = kelvin.Value(kelvin::SetTextureBorderColor + base);
            const std::uint32_t minify = filter >> 16 & 0xFF;
            const std::uint32_t magnify = filter >> 24 & 0xF;
            render::SamplerDescription sampler{
                .Minify = minify == 1 || minify == 3 || minify == 5 ? render::Filter::Nearest : render::Filter::Linear,
                .Magnify = magnify == 1 ? render::Filter::Nearest : render::Filter::Linear,
                .U = AddressMode(address & 0xF),
                .V = AddressMode(address >> 8 & 0xF),
                .W = AddressMode(address >> 16 & 0xF),
                // Signed 5.8 fixed point in bits 0 to 12.
                .LevelBias = static_cast<float>(static_cast<std::int32_t>(filter << 19) >> 19) / 256.0f,
                // The border can only be opaque white or transparent black.
                .WhiteBorder = (border >> 24) >= 0x80 && (border >> 8 & 0xFF) >= 0x80,
            };
            if (levels > 1 && minify > 2 && minify != 7)
            {
                sampler.Mipmap = minify <= 4 ? render::MipmapMode::Nearest : render::MipmapMode::Linear;
            }
            return sampler;
        }
    }

    void GPU::BeginPrimitive(Primitive topology)
    {
        primitive = topology;
        source = VertexSource::None;
        ranges.clear();
        elements.clear();
        elementBounds = {};
        inlineWords.clear();
        immediateVertices.clear();
    }

    void GPU::EndPrimitive(std::span<const std::uint16_t> directIndices)
    {
        Draw(directIndices);
        primitive = Primitive::None;
        source = VertexSource::None;
    }

    void GPU::DrawArrays(Primitive topology, std::uint32_t first, std::uint32_t count)
    {
        if (count == 0)
        {
            return;
        }
        BeginPrimitive(topology);
        source = VertexSource::Arrays;
        ranges.push_back({ first, count });
        EndPrimitive();
    }

    void GPU::DrawElements(Primitive topology, std::span<const std::uint16_t> elementIndices)
    {
        if (elementIndices.empty())
        {
            return;
        }
        BeginPrimitive(topology);
        source = VertexSource::Arrays;
        if (!NeedsRewrite(topology))
        {
            EndPrimitive(elementIndices);
            return;
        }
        elementBounds = WidenIndices(elementIndices, elements);
        EndPrimitive();
    }

    void GPU::DrawInline(Primitive topology, std::span<const std::byte> inlineArray)
    {
        if (inlineArray.empty())
        {
            return;
        }
        BeginPrimitive(topology);
        source = VertexSource::Inline;
        inlineVertices = inlineArray;
        EndPrimitive();
        inlineVertices = {};
    }

    void GPU::AddImmediateVertex()
    {
        if (primitive == Primitive::None || (source != VertexSource::None && source != VertexSource::Immediate))
        {
            return;
        }
        source = VertexSource::Immediate;
        const auto& attributes = kelvin.GetInlineAttributes();
        immediateVertices.insert(immediateVertices.end(), attributes.begin(), attributes.end());
    }

    FragmentShaderKey GPU::GetFragmentKey() const
    {
        using namespace kelvin;
        FragmentShaderKey key;
        key.CombinerControl = kelvin.Value(SetCombinerControl);
        for (std::uint32_t i = 0; i < shader::nv2a::CombinerStages; i++)
        {
            key.ColorInputs[i] = kelvin.Value(SetCombinerColorInput + i * 4);
            key.ColorOutputs[i] = kelvin.Value(SetCombinerColorOutput + i * 4);
            key.AlphaInputs[i] = kelvin.Value(SetCombinerAlphaInput + i * 4);
            key.AlphaOutputs[i] = kelvin.Value(SetCombinerAlphaOutput + i * 4);
        }
        // Stages past the count change nothing.
        for (std::uint32_t i = std::min<std::uint32_t>(key.CombinerControl & 0xFF, shader::nv2a::CombinerStages); i < shader::nv2a::CombinerStages; i++)
        {
            key.ColorInputs[i] = key.ColorOutputs[i] = key.AlphaInputs[i] = key.AlphaOutputs[i] = 0;
        }
        key.FinalInputs0 = kelvin.Value(SetCombinerSpecularFogCW0);
        key.FinalInputs1 = kelvin.Value(SetCombinerSpecularFogCW1);
        key.StageProgram = kelvin.Value(SetShaderStageProgram);
        key.OtherStageInput = kelvin.Value(SetShaderOtherStageInput);
        key.DotMapping = kelvin.Value(SetDotRGBMapping);
        key.ClipPlaneMode = kelvin.Value(SetShaderClipPlaneMode);
        key.AlphaTest = kelvin.Value(SetAlphaTestEnable) != 0;
        key.AlphaFunction = static_cast<std::uint8_t>(key.AlphaTest ? kelvin.Value(SetAlphaFunc) & 7 : 7);
        key.FlatShading = kelvin.Value(SetShadeMode) == 0x1D00;
        key.TwoSidedLighting = kelvin.Value(SetTwoSideLightEnable) != 0;
        return key;
    }

    void GPU::FillFragmentConstants(shader::nv2a::FragmentConstants& constants) const
    {
        using namespace kelvin;
        for (std::uint32_t i = 0; i < shader::nv2a::CombinerStages; i++)
        {
            constants.Factor0[i] = ColorOf(kelvin.Value(SetCombinerFactor0 + i * 4));
            constants.Factor1[i] = ColorOf(kelvin.Value(SetCombinerFactor1 + i * 4));
        }
        constants.FinalFactor[0] = ColorOf(kelvin.Value(SetSpecularFogFactor));
        constants.FinalFactor[1] = ColorOf(kelvin.Value(SetSpecularFogFactor + 4));
        // Red in the low byte.
        const std::uint32_t fog = kelvin.Value(SetFogColor);
        constants.FogColor = {
            static_cast<float>(fog & 0xFF) / 255.0f,
            static_cast<float>(fog >> 8 & 0xFF) / 255.0f,
            static_cast<float>(fog >> 16 & 0xFF) / 255.0f,
            static_cast<float>(fog >> 24) / 255.0f,
        };
        constants.AlphaReference = { static_cast<float>(kelvin.Value(SetAlphaRef) & 0xFF), 0.0f, 0.0f, 0.0f };
        for (std::uint32_t i = 0; i < shader::nv2a::TextureStages; i++)
        {
            const std::uint32_t base = i * TextureStride;
            for (std::uint32_t j = 0; j < 4; j++)
            {
                constants.BumpMatrix[i][j] = kelvin.FloatValue(SetTextureBumpEnvMatrix + base + j * 4);
            }
            constants.BumpLuminance[i] = { kelvin.FloatValue(SetTextureBumpEnvScale + base), kelvin.FloatValue(SetTextureBumpEnvOffset + base), 0.0f, 0.0f };
        }
    }

    void GPU::UpdateVertexConstants()
    {
        const float depthMaximum = zeta.Format == ZetaFormat::Z16 ? 65535.0f : 16777215.0f;
        const Vec4 surface{ static_cast<float>(passSize.Width), static_cast<float>(passSize.Height), 1.0f / depthMaximum, 0.0f };
        const std::uint64_t generation = kelvin.GetVertexUniformGeneration();
        if (generation != vertexGeneration)
        {
            vertexConstants.Constants = kelvin.GetConstants();
            vertexConstants.InlineAttributes = kelvin.GetInlineAttributes();
            vertexConstants.Fog = { kelvin.FloatValue(kelvin::SetFogParams), kelvin.FloatValue(kelvin::SetFogParams + 4), 0.0f, 0.0f };
            vertexGeneration = generation;
        }
        else if (vertexConstants.Surface == surface)
        {
            return;
        }
        vertexConstants.Surface = surface;
        vertexConstantsVersion++;
    }

    void GPU::ResampleTarget(std::uint32_t stage, render::Extent sourceSize, FragmentShaderKey& key, shader::nv2a::FragmentConstants& constants) const
    {
        const TargetResampling policy = targetResampling.load(std::memory_order_relaxed);
        if (!policy || (scaleX == 1.0f && scaleY == 1.0f) || color.Format == ColorFormat::None || color.Memory.Width == 0 || color.Memory.Height == 0 || sourceSize.Width == 0 || sourceSize.Height == 0)
        {
            return;
        }
        const float targetScale = static_cast<float>(Scaled(sourceSize).Width) / static_cast<float>(sourceSize.Width);
        const TargetRead read{
            .SourceWidth = sourceSize.Width,
            .SourceHeight = sourceSize.Height,
            .DestinationWidth = color.Memory.Width,
            .DestinationHeight = color.Memory.Height,
            .SceneWidth = backBufferSize.Width,
            .SceneHeight = backBufferSize.Height,
            .Scale = targetScale,
        };
        ResampleKernel kernel;
        if (!policy(read, kernel) || !(kernel.Footprint > 0.0f) || !(kernel.Density > 0.0f))
        {
            return;
        }
        // Taps along each axis: Density a rendered pixel over the footprint.
        constexpr float MostTaps = 32.0f;
        const float taps = std::clamp(std::ceil(kernel.Footprint * targetScale * kernel.Density), 1.0f, MostTaps);
        if (taps == 1.0f)
        {
            return;
        }
        constants.TextureSpread[stage] = { kernel.Footprint / (taps * static_cast<float>(sourceSize.Width)), kernel.Footprint / (taps * static_cast<float>(sourceSize.Height)), taps, 0.0f };
        key.BoxTaps |= static_cast<std::uint8_t>(1u << stage);
    }

    void GPU::BindTextures(render::DrawCall& call, FragmentShaderKey& key, shader::nv2a::FragmentConstants& constants)
    {
        using namespace kelvin;
        const std::uint64_t frame = renderer.GetFrameIndex();
        TakeMaterials();
        for (std::uint32_t stage = 0; stage < shader::nv2a::TextureStages; stage++)
        {
            const std::uint32_t base = stage * TextureStride;
            const std::uint32_t control0 = kelvin.Value(SetTextureControl0 + base);
            constants.MaterialParameters[stage] = {};
            constants.TextureScale[stage] = { 1.0f, 1.0f, 1.0f, 1.0f };
            constants.TextureSpread[stage] = { 0.0f, 0.0f, 1.0f, 0.0f };
            key.Textures[stage] = TextureKind::None;
            if (!shader::nv2a::StageSamples(shader::nv2a::GetStageMode(key.StageProgram, stage)))
            {
                continue;
            }
            const auto state = TextureStageState::Capture(kelvin, stage);
            const std::optional<TextureFormatInfo> info = GetTextureFormatInfo(state.Format >> 8 & 0xFF);
            const bool linear = info && info->Layout == TextureLayout::Linear;
            render::TextureBinding& binding = call.Textures[stage];
            binding.Type = state.GetType();
            TextureKind kind = state.GetKind(linear);
            render::Extent size{ state.ImageRect >> 16, state.ImageRect & 0xFFFF };
            std::uint32_t levels = 1;
            bool materialLevels = false;
            bool titleTexture = false;
            const auto material = binding.Type == render::TextureType::Texture2D ? materials.find(state.Address) : materials.end();
            if (control0 >> 30 & 1 && material != materials.end())
            {
                // The texture is read through a module's material.
                binding.Texture = material->second.Texture;
                levels = material->second.Levels;
                materialLevels = levels > 1;
                key.Materials[stage] = material->second.Number;
                constants.MaterialParameters[stage] = { material->second.Parameters[0], material->second.Parameters[1], material->second.Parameters[2], material->second.Parameters[3] };
            }
            else if (control0 >> 30 & 1)
            {
                bool depth = false;
                if (const TargetKey* target = binding.Type == render::TextureType::Texture2D ? SurfaceAt(state.Address, depth) : nullptr)
                {
                    // The title draws into the texture's memory: sample what it drew.
                    binding.Target = targets.at(*target).Handle;
                    size = { target->Width, target->Height };
                    if (!depth && target->Address != color.Memory.Address)
                    {
                        ResampleTarget(stage, size, key, constants);
                    }
                }
                else
                {
                    const CachedTexture cached = textures.Texture(state, frame);
                    binding.Texture = cached.Texture;
                    if (cached.Texture)
                    {
                        kind = cached.Kind;
                        size = cached.Size;
                        titleTexture = true;
                    }
                    levels = cached.OverrideLevels ? cached.OverrideLevels : std::max(state.Format >> 16 & 0xF, 1u);
                }
            }
            binding.Sampler = SamplerOf(kelvin, stage, levels);
            if (titleTexture)
            {
                if (const auto adjust = textureSampling.load(std::memory_order_relaxed))
                {
                    adjust(binding.Sampler, levels);
                }
            }
            if (materialLevels)
            {
                binding.Sampler.Minify = render::Filter::Linear;
                binding.Sampler.Magnify = render::Filter::Linear;
                binding.Sampler.Mipmap = render::MipmapMode::Linear;
                binding.Sampler.LevelBias = 0.0f;
            }
            if (titleTexture && levels > 1 && !interface && passDepth && color.Memory.Address == backBuffer)
                binding.Sampler.LevelBias += sceneSample.LevelBias;
            key.Textures[stage] = kind;
            key.AlphaKill |= static_cast<std::uint8_t>((control0 >> 2 & 1) << stage);
            if (kind == TextureKind::Texel2D && size.Width && size.Height)
            {
                constants.TextureScale[stage] = { 1.0f / static_cast<float>(size.Width), 1.0f / static_cast<float>(size.Height), 1.0f, 1.0f };
            }
        }
    }

    bool GPU::AttachScene(SceneObserver& observer) noexcept
    {
        return AttachScene(observer, SceneStage::Prepare);
    }

    bool GPU::AttachScene(SceneObserver& observer, SceneStage stage) noexcept
    {
        // Fill the two slots from opposite ends. Never move a live observer
        // while the recording thread could be traversing the array.
        static_assert(std::tuple_size_v<decltype(sceneObservers)> == 2);
        std::lock_guard lock(sceneRegistration);
        std::atomic<SceneObserver*>* available = nullptr;
        for (auto& slot : sceneObservers)
        {
            auto* active = slot.load(std::memory_order_relaxed);
            if (active == &observer)
                return false;
            if (!active && (!available || stage == SceneStage::Capture))
                available = &slot;
        }
        if (!available)
            return false;
        available->store(&observer, std::memory_order_release);
        return true;
    }

    void GPU::DetachScene(SceneObserver& observer) noexcept
    {
        std::lock_guard lock(sceneRegistration);
        for (auto& slot : sceneObservers)
            if (slot.load(std::memory_order_relaxed) == &observer)
                slot.store(nullptr, std::memory_order_release);
    }

    void GPU::MarkPass(render::PassObserver& observer, std::span<const std::byte> data)
    {
        for (auto& slot : sceneObservers)
        {
            auto* active = slot.load(std::memory_order_acquire);
            if (active != &observer)
                continue;
            const auto result = active->RecordMarker(data);
            if (result.empty() && !data.empty())
                return;
            data = result;
            break;
        }
        renderer.MarkPass(observer, data);
    }

    void GPU::FillState(render::DrawCall& call) const
    {
        using namespace kelvin;
        render::BlendState& blend = call.Pipeline.Blend;
        blend.Enable = kelvin.Value(SetBlendEnable) != 0;
        blend.SourceColor = blend.SourceAlpha = BlendFactor(kelvin.Value(SetBlendFuncSFactor));
        blend.DestinationColor = blend.DestinationAlpha = BlendFactor(kelvin.Value(SetBlendFuncDFactor));
        blend.ColorOperation = blend.AlphaOperation = BlendOperation(kelvin.Value(SetBlendEquation));
        const std::uint32_t mask = kelvin.Value(SetColorMask);
        blend.WriteMask = static_cast<std::uint8_t>((mask >> 16 & 1) | (mask >> 8 & 1) << 1 | (mask & 1) << 2 | (mask >> 24 & 1) << 3);
        call.Pipeline.ColorFormat = passColor ? colorFormat : render::Format::Unknown;
        call.Pipeline.DepthFormat = GetPassDepthFormat();

        render::DrawState& state = call.State;
        state.DepthTest = passDepth && kelvin.Value(SetDepthTestEnable) != 0;
        state.DepthWrite = state.DepthTest && kelvin.Value(SetDepthMask) != 0;
        state.DepthCompare = CompareOperation(kelvin.Value(SetDepthFunc));
        state.Stencil = {
            .Enable = passDepth && kelvin.Value(SetStencilTestEnable) != 0,
            .Fail = StencilOperation(kelvin.Value(SetStencilOpFail)),
            .DepthFail = StencilOperation(kelvin.Value(SetStencilOpZFail)),
            .Pass = StencilOperation(kelvin.Value(SetStencilOpZPass)),
            .Compare = CompareOperation(kelvin.Value(SetStencilFunc)),
            .Reference = static_cast<std::uint8_t>(kelvin.Value(SetStencilFuncRef)),
            .CompareMask = static_cast<std::uint8_t>(kelvin.Value(SetStencilFuncMask)),
            .WriteMask = static_cast<std::uint8_t>(kelvin.Value(SetStencilMask)),
        };
        if (kelvin.Value(SetCullFaceEnable))
        {
            switch (kelvin.Value(SetCullFace))
            {
            case 0x404:
                state.Cull = render::CullMode::Front;
                break;
            case 0x408:
                state.Cull = render::CullMode::FrontAndBack;
                break;
            default:
                state.Cull = render::CullMode::Back;
                break;
            }
        }
        state.Front = kelvin.Value(SetFrontFace) == 0x900 ? render::FrontFace::Clockwise : render::FrontFace::CounterClockwise;
        state.DepthBias = kelvin.Value(SetPolyOffsetFillEnable) != 0;
        state.DepthBiasConstant = kelvin.FloatValue(SetPolygonOffsetBias);
        state.DepthBiasSlope = kelvin.FloatValue(SetPolygonOffsetScaleFactor);
        state.BlendConstant = ColorOf(kelvin.Value(SetBlendColor));
        state.Viewport = { 0, 0, passTargetSize.Width, passTargetSize.Height };
        if (!interface && state.DepthTest && color.Memory.Address == backBuffer)
        {
            state.OffsetX = sceneSample.X;
            state.OffsetY = sceneSample.Y;
        }
        state.Scissor = SurfaceClip();
    }

    render::Rect GPU::SurfaceClip() const
    {
        const render::Rect whole = { 0, 0, passTargetSize.Width, passTargetSize.Height };
        if (passSize.Width == 0 || passSize.Height == 0)
        {
            return whole;
        }
        // Each holds its start in its low half and its length in its high half.
        const std::uint32_t horizontal = kelvin.Value(kelvin::SetSurfaceClipHorizontal);
        const std::uint32_t vertical = kelvin.Value(kelvin::SetSurfaceClipVertical);
        const std::uint32_t x = horizontal & 0xFFFF;
        const std::uint32_t y = vertical & 0xFFFF;
        const std::uint32_t width = horizontal >> 16;
        const std::uint32_t height = vertical >> 16;
        if (x == 0 && y == 0 && width >= passSize.Width && height >= passSize.Height)
        {
            return whole;
        }
        // The first target pixel whose centre lies at or past at, on the target.
        const auto edge = [](std::uint32_t at, std::uint32_t surface, std::uint32_t target)
        {
            const double centre = std::ceil(static_cast<double>(at) * target / surface - 0.5);
            return static_cast<std::int32_t>(std::clamp(centre, 0.0, static_cast<double>(target)));
        };
        const std::int32_t left = edge(x, passSize.Width, passTargetSize.Width);
        const std::int32_t top = edge(y, passSize.Height, passTargetSize.Height);
        const std::int32_t right = edge(x + width, passSize.Width, passTargetSize.Width);
        const std::int32_t bottom = edge(y + height, passSize.Height, passTargetSize.Height);
        return { left, top, static_cast<std::uint32_t>(std::max(right - left, 0)), static_cast<std::uint32_t>(std::max(bottom - top, 0)) };
    }

    void GPU::Draw(std::span<const std::uint16_t> directIndices)
    {
        using namespace kelvin;
        const std::optional<render::Topology> topology = TopologyOf(primitive);
        if (!topology || source == VertexSource::None)
        {
            return;
        }
        // As the console compares it: what passes always and writes nothing needs no depth.
        const bool depthTest = kelvin.Value(SetDepthTestEnable) != 0 && (kelvin.Value(SetDepthMask) != 0 || CompareOperation(kelvin.Value(SetDepthFunc)) != render::CompareOperation::Always);
        // The interface masks with depth at its own size where it can; stencil stays the scene's.
        SelectDensity((depthTest && !HasInterfaceDepth()) || kelvin.Value(SetStencilTestEnable) != 0, false);
        if (depthTest && !interfaceZetaWanted && interface && color.Memory.Address == backBuffer)
        {
            const auto entry = targets.find({ color.Memory.Address, color.Memory.Width, color.Memory.Height, 0 });
            if (entry != targets.end() && entry->second.Interface)
            {
                interfaceZetaWanted = true;
                // Opened before the interface drew with depth this frame.
                renderer.EndPass();
            }
        }
        BeginPass();
        if (!renderer.IsInPass())
        {
            return;
        }

        // The vertex shader's code, without the arrays, which decide which attributes it reads
        // from them.
        VertexShaderKey fixedKey;
        const bool programmable = (kelvin.Value(SetTransformExecutionMode) & 3) == 2;
        VertexShaderKey& vertexKey = programmable ? programKey : fixedKey;
        if (programmable)
        {
            vertexKey.BeginProgram(kelvin.GetProgram(), kelvin.Value(SetTransformProgramStart));
        }
        vertexKey.FlatShading = kelvin.Value(SetShadeMode) == 0x1D00;
        if (kelvin.Value(SetFogEnable))
        {
            switch (kelvin.Value(SetFogMode))
            {
            case 0x2601:
                vertexKey.Fog = FogFunction::Linear;
                break;
            case 0x800:
                vertexKey.Fog = FogFunction::Exponential;
                break;
            case 0x801:
                vertexKey.Fog = FogFunction::ExponentialSquared;
                break;
            case 0x802:
                vertexKey.Fog = FogFunction::ExponentialAbsolute;
                break;
            case 0x803:
                vertexKey.Fog = FogFunction::ExponentialSquaredAbsolute;
                break;
            case 0x804:
                vertexKey.Fog = FogFunction::LinearAbsolute;
                break;
            default:
                break;
            }
            if (!vertexKey.Program)
            {
                switch (kelvin.Value(SetFogGenMode))
                {
                case 1:
                    vertexKey.FogFrom = FogSource::Radial;
                    break;
                case 2:
                    vertexKey.FogFrom = FogSource::Planar;
                    break;
                case 3:
                    vertexKey.FogFrom = FogSource::AbsolutePlanar;
                    break;
                case 6:
                    vertexKey.FogFrom = FogSource::FogCoordinate;
                    break;
                default:
                    break;
                }
            }
        }
        if (!vertexKey.Program)
        {
            for (std::uint32_t i = 0; i < shader::nv2a::TextureStages; i++)
            {
                vertexKey.TextureMatrices |= static_cast<std::uint8_t>((kelvin.Value(SetTextureMatrixEnable + i * 4) != 0) << i);
            }
        }
        const std::uint16_t inputs = shader::nv2a::VertexShaderInputs(vertexKey);

        // The vertices.
        render::DrawCall call;
        call.Pipeline.PrimitiveTopology = *topology;
        std::uint32_t first = 0;
        std::uint32_t last = 0;
        const bool rewrite = NeedsRewrite(primitive);
        bool indexed = rewrite;
        sequence.clear();
        if (source == VertexSource::Arrays)
        {
            // The vertices the indices span, from the bounds gathered with them.
            IndexBounds bounds;
            if (!directIndices.empty())
            {
                indexed = true;
                bounds = GetIndexBounds(directIndices);
            }
            else if (!elements.empty())
            {
                indexed = true;
                bounds = elementBounds;
                // The elements are gathered again for the next primitive.
                sequence.swap(elements);
            }
            else if (ranges.size() == 1 && !indexed)
            {
                first = ranges.front().First;
                last = first + ranges.front().Count - 1;
            }
            else
            {
                indexed = true;
                for (const ArrayRange& range : ranges)
                {
                    for (std::uint32_t i = 0; i < range.Count; i++)
                    {
                        sequence.push_back(range.First + i);
                    }
                    bounds.Add({ range.First, range.First + range.Count - 1 });
                }
            }
            if (indexed)
            {
                if (bounds.IsEmpty())
                {
                    return;
                }
                first = bounds.Lowest;
                last = bounds.Highest;
            }

            // Attributes interleaved in one buffer share a binding, so that their vertices
            // are streamed once rather than once for each attribute.
            struct ArrayAttribute
            {
                std::uint32_t Attribute;
                AttributeLayout Layout;
                bjit::guest::Address Start;
                bjit::guest::Address Base = 0;
                std::optional<std::uint8_t> Binding;
            };

            std::array<ArrayAttribute, Attributes> arrays;
            std::uint32_t arrayCount = 0;
            for (std::uint32_t attribute = 0; attribute < Attributes; attribute++)
            {
                if ((inputs >> attribute & 1) == 0)
                {
                    continue;
                }
                ArrayAttribute& array = arrays[arrayCount];
                ReadAttributeLayout(kelvin, attribute, array.Layout);
                if (array.Layout.Enabled)
                {
                    array.Attribute = attribute;
                    array.Start = array.Layout.Address + first * array.Layout.Stride;
                    array.Base = 0;
                    array.Binding.reset();
                    arrayCount++;
                }
            }
            const std::span<ArrayAttribute> enabled = std::span(arrays).first(arrayCount);
            std::sort(enabled.begin(), enabled.end(), [](const ArrayAttribute& a, const ArrayAttribute& b)
            {
                return a.Start < b.Start;
            });
            for (std::uint32_t group = 0; group < enabled.size();)
            {
                const bjit::guest::Address base = enabled[group].Start;
                const std::uint32_t stride = enabled[group].Layout.Stride;
                std::uint32_t end = group;
                std::size_t bytes = 0;
                for (; end < enabled.size(); end++)
                {
                    const ArrayAttribute& member = enabled[end];
                    const bjit::guest::Address offset = member.Start - base;
                    if (end != group && (member.Layout.Stride != stride || offset >= stride))
                    {
                        break;
                    }
                    bytes = std::max(bytes, offset + std::size_t{ last - first } * stride + member.Layout.ReadBytes);
                }
                if (const std::byte* data = Physical(base, bytes))
                {
                    const std::uint8_t binding = call.Pipeline.BindingCount++;
                    call.Pipeline.Bindings[binding] = { stride };
                    call.Vertices[binding] = { data, bytes };
                    // The array from its first vertex, where a copy of it can stand in.
                    const bjit::guest::Address array = base - first * stride;
                    if (array <= base && Physical(array, base - array + bytes))
                    {
                        if (const auto cached = vertices.Buffer(array, base, bytes, renderer.GetFrameIndex()))
                        {
                            call.VertexBuffers[binding] = *cached;
                        }
                    }
                    for (; group < end; group++)
                    {
                        enabled[group].Base = base;
                        enabled[group].Binding = binding;
                    }
                }
                group = end;
            }
            for (const ArrayAttribute& array : enabled)
            {
                if (array.Binding)
                {
                    call.Pipeline.Attributes[call.Pipeline.AttributeCount++] = { static_cast<std::uint8_t>(array.Attribute), *array.Binding, array.Layout.Format, array.Start - array.Base };
                    vertexKey.ArrayInputs |= static_cast<std::uint16_t>(1u << array.Attribute);
                    vertexKey.Decode[array.Attribute] = array.Layout.Decode;
                }
            }
            call.Count = last - first + 1;
        }
        else if (source == VertexSource::Inline)
        {
            // Each enabled attribute in order, packed.
            std::array<std::uint32_t, Attributes> offsets{};
            std::array<AttributeLayout, Attributes> layouts{};
            std::uint32_t stride = 0;
            for (std::uint32_t attribute = 0; attribute < Attributes; attribute++)
            {
                ReadAttributeLayout(kelvin, attribute, layouts[attribute]);
                if (layouts[attribute].Enabled)
                {
                    offsets[attribute] = stride;
                    stride += layouts[attribute].Bytes;
                }
            }
            if (stride == 0)
            {
                return;
            }
            // Attributes read wider than they are read past the last vertex.
            std::uint32_t overrun = 0;
            for (std::uint32_t attribute = 0; attribute < Attributes; attribute++)
            {
                if (layouts[attribute].Enabled && offsets[attribute] + layouts[attribute].ReadBytes > stride)
                {
                    overrun = std::max(overrun, offsets[attribute] + layouts[attribute].ReadBytes - stride);
                }
            }
            std::span<const std::byte> data = inlineVertices;
            std::size_t bytes = data.size();
            if (data.empty() || overrun)
            {
                // The words, with room past the last vertex: title memory there may not
                // be there to read.
                if (!data.empty())
                {
                    inlineWords.resize((bytes + 3) / 4);
                    std::memcpy(inlineWords.data(), data.data(), bytes);
                }
                else
                {
                    bytes = inlineWords.size() * 4;
                }
                inlineWords.resize((bytes + overrun + 3) / 4);
                data = std::as_bytes(std::span(inlineWords)).first(bytes + overrun);
            }
            const std::uint32_t vertexCount = static_cast<std::uint32_t>(bytes / stride);
            for (std::uint32_t attribute = 0; attribute < Attributes; attribute++)
            {
                if (layouts[attribute].Enabled && (inputs >> attribute & 1))
                {
                    call.Pipeline.Attributes[call.Pipeline.AttributeCount++] = { static_cast<std::uint8_t>(attribute), 0, layouts[attribute].Format, offsets[attribute] };
                    vertexKey.ArrayInputs |= static_cast<std::uint16_t>(1u << attribute);
                    vertexKey.Decode[attribute] = layouts[attribute].Decode;
                }
            }
            call.Pipeline.BindingCount = 1;
            call.Pipeline.Bindings[0] = { stride };
            call.Vertices[0] = data;
            call.Count = vertexCount;
        }
        else
        {
            for (std::uint32_t attribute = 0; attribute < Attributes; attribute++)
            {
                if (inputs >> attribute & 1)
                {
                    call.Pipeline.Attributes[call.Pipeline.AttributeCount++] = {
                        static_cast<std::uint8_t>(attribute), 0, { render::VertexComponent::Float32, 4 }, attribute * static_cast<std::uint32_t>(sizeof(Kelvin::Vector))
                    };
                }
            }
            vertexKey.ArrayInputs = inputs;
            call.Pipeline.BindingCount = 1;
            call.Pipeline.Bindings[0] = { ImmediateStride };
            call.Vertices[0] = std::as_bytes(std::span(immediateVertices));
            call.Count = static_cast<std::uint32_t>(immediateVertices.size() / Attributes);
        }
        if (call.Count == 0)
        {
            return;
        }
        if (!directIndices.empty())
        {
            if (first != 0)
            {
                rebasedIndices.resize(directIndices.size());
                std::ranges::transform(directIndices, rebasedIndices.begin(), [first](std::uint16_t index)
                {
                    return static_cast<std::uint16_t>(index - first);
                });
                directIndices = rebasedIndices;
            }
            call.Indices = std::as_bytes(directIndices);
            call.Count = static_cast<std::uint32_t>(directIndices.size());
        }
        else if (indexed)
        {
            if (sequence.empty())
            {
                for (std::uint32_t i = 0; i < call.Count; i++)
                {
                    sequence.push_back(first + i);
                }
            }
            if (rewrite)
            {
                RewritePrimitive(primitive, sequence, indices);
            }
            auto& assembled = rewrite ? indices : sequence;
            if (first != 0)
            {
                for (std::uint32_t& index : assembled)
                {
                    index -= first;
                }
            }
            call.Indices = std::as_bytes(std::span(assembled));
            call.WideIndices = true;
            call.Count = static_cast<std::uint32_t>(assembled.size());
            if (call.Count == 0)
            {
                return;
            }
        }

        // Shaders, textures, state and uniforms.
        FragmentShaderKey fragmentKey = this->GetFragmentKey();
        shader::nv2a::FragmentConstants fragment;
        BindTextures(call, fragmentKey, fragment);
        // A texture over a surface drawn as the other view ends the pass to convert it.
        BeginPass();
        if (!renderer.IsInPass())
        {
            return;
        }
        const ShaderCache::Shaders vertexShaders = shaders.VertexShader(vertexKey);
        const ShaderCache::Shaders fragmentShaders = shaders.FragmentShader(fragmentKey);
        call.Pipeline.VertexShader = vertexShaders.Specialized;
        call.Pipeline.FragmentShader = fragmentShaders.Specialized;
        if (!call.Pipeline.VertexShader || !call.Pipeline.FragmentShader)
        {
            return;
        }
        FillState(call);
        if (vertexShaders.General && fragmentShaders.General)
        {
            FillFallback(call, vertexShaders, fragmentShaders);
        }
        UpdateVertexConstants();
        call.VertexUniforms = { std::as_bytes(std::span(&vertexConstants, 1)), vertexConstantsVersion };
        FillFragmentConstants(fragment);
        if (fragmentConstantsVersion == 0 || std::memcmp(&fragment, &fragmentConstants, sizeof(fragment)) != 0)
        {
            fragmentConstants = fragment;
            fragmentConstantsVersion++;
        }
        call.FragmentUniforms = { std::as_bytes(std::span(&fragmentConstants, 1)), fragmentConstantsVersion };
        if (!interface && color.Memory.Address == backBuffer && passDepthEntry)
        {
            for (auto& slot : sceneObservers)
                if (auto* active = slot.load(std::memory_order_acquire))
                    active->SceneDraw(kelvin, fragmentKey, call);
            // All observers see the geometry even when it contributes no samples.
            if (!call.Pipeline.Blend.WriteMask && !call.State.DepthWrite && !call.State.Stencil.Enable && !call.Pipeline.MaterialWriteMask)
                return;
        }
        renderer.Draw(call);
        NoteWrites(call.Pipeline.ColorFormat != render::Format::Unknown && call.Pipeline.Blend.WriteMask != 0, (call.State.DepthTest && call.State.DepthWrite) || call.State.Stencil.Enable);
    }
}
