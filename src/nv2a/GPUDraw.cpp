#include <brunner/nv2a/GPU.hpp>

#include "Log.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <optional>
#include <utility>

// The GPU's draws: gathering a primitive's vertices from the methods, and translating the
// Kelvin state into the renderer's draw call.
namespace brunner::nv2a
{
    namespace
    {
        using shader::nv2a::AttributeDecode;
        using shader::nv2a::FogFunction;
        using shader::nv2a::FogSource;
        using shader::nv2a::FragmentShaderKey;
        using shader::nv2a::TextureKind;
        using shader::nv2a::Vec4;
        using shader::nv2a::VertexShaderKey;

        constexpr bjit::Address PhysicalWindow = 0x80000000;
        // The physical memory DMA contexts reach.
        constexpr std::uint32_t PhysicalSize = 128u << 20;
        // Bytes an immediate-mode vertex takes: every attribute's inline value.
        constexpr std::uint32_t ImmediateStride = kelvin::Attributes * sizeof(Kelvin::Vector);

        // NV097_SET_VERTEX_DATA_ARRAY_FORMAT's types.
        enum ArrayType : std::uint32_t
        {
            UnsignedByteD3D = 0,
            Short = 1,
            Float = 2,
            UnsignedByteOGL = 4,
            ShortUnnormalized = 5,
            Compressed = 6
        };

        // How one attribute's array is read.
        struct AttributeLayout
        {
            bool Enabled = false;
            render::VertexFormat Format;
            AttributeDecode Decode = AttributeDecode::Plain;
            // Bytes the attribute takes in a vertex, and bytes the fetch reads, which is
            // more where three components are read as four.
            std::uint32_t Bytes = 0;
            std::uint32_t ReadBytes = 0;
            std::uint32_t Stride = 0;
            bjit::Address Address = 0;
        };

        // Fills layout in place: returned, it would be copied out of the stores that just
        // made it, wider than they wrote, which the processor cannot forward.
        void attributeLayout(const Kelvin& kelvin, std::uint32_t attribute, AttributeLayout& layout)
        {
            const std::uint32_t format = kelvin.value(kelvin::SetVertexDataArrayFormat + attribute * 4);
            const std::uint32_t components = format >> 4 & 0xF;
            layout = {};
            if (components == 0)
            {
                return;
            }
            layout.Enabled = true;
            layout.Stride = format >> 8;
            layout.Address = PhysicalWindow + (kelvin.value(kelvin::SetVertexDataArrayOffset + attribute * 4) & 0x7FFFFFFF);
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

        // The general shaders' pipeline for a draw: the draw's own, but for the shaders, and
        // for vertex inputs, which the general vertex shader reads all of, as floats.
        void fillFallback(render::DrawCall& call, const ShaderCache::Shaders& vertex, const ShaderCache::Shaders& fragment)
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

        // Title memory in the physical window, where all of it is.
        const std::byte* physical(bjit::Address address, std::size_t bytes)
        {
            if (address < PhysicalWindow || address - PhysicalWindow + bytes > PhysicalSize)
            {
                return nullptr;
            }
            return bjit::toPointer<const std::byte>(address);
        }

        render::BlendFactor blendFactor(std::uint32_t value)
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

        render::BlendOperation blendOperation(std::uint32_t value)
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

        // GL's comparisons, 0x200 (never) to 0x207 (always), in the abstraction's order.
        render::CompareOperation compareOperation(std::uint32_t value)
        {
            return static_cast<render::CompareOperation>(value & 7);
        }

        render::StencilOperation stencilOperation(std::uint32_t value)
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

        // A8R8G8B8 to red, green, blue and alpha from 0 to 1.
        Vec4 colorOf(std::uint32_t value)
        {
            return { static_cast<float>(value >> 16 & 0xFF) / 255.0f, static_cast<float>(value >> 8 & 0xFF) / 255.0f, static_cast<float>(value & 0xFF) / 255.0f,
                     static_cast<float>(value >> 24) / 255.0f };
        }

        render::AddressMode addressMode(std::uint32_t value)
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

        render::SamplerDescription samplerOf(const Kelvin& kelvin, std::uint32_t stage, std::uint32_t levels)
        {
            const std::uint32_t base = stage * kelvin::TextureStride;
            const std::uint32_t address = kelvin.value(kelvin::SetTextureAddress + base);
            const std::uint32_t filter = kelvin.value(kelvin::SetTextureFilter + base);
            const std::uint32_t border = kelvin.value(kelvin::SetTextureBorderColor + base);
            const std::uint32_t minify = filter >> 16 & 0xFF;
            const std::uint32_t magnify = filter >> 24 & 0xF;
            render::SamplerDescription sampler{
                .Minify = minify == 1 || minify == 3 || minify == 5 ? render::Filter::Nearest : render::Filter::Linear,
                .Magnify = magnify == 1 ? render::Filter::Nearest : render::Filter::Linear,
                .Mipmap = levels <= 1 || minify <= 2 || minify == 7 ? render::MipmapMode::None
                          : minify <= 4                             ? render::MipmapMode::Nearest
                                                                    : render::MipmapMode::Linear,
                .U = addressMode(address & 0xF),
                .V = addressMode(address >> 8 & 0xF),
                .W = addressMode(address >> 16 & 0xF),
                // Signed 5.8 fixed point in bits 0 to 12.
                .LevelBias = static_cast<float>(static_cast<std::int32_t>(filter << 19) >> 19) / 256.0f,
                // The border can only be opaque white or transparent black.
                .WhiteBorder = (border >> 24) >= 0x80 && (border >> 8 & 0xFF) >= 0x80,
            };
            return sampler;
        }

        std::uint64_t mix(std::uint64_t hash, std::uint64_t value) noexcept
        {
            return hash ^ (value + 0x9E3779B97F4A7C15ull + (hash << 6) + (hash >> 2));
        }
    }

    void GPU::beginPrimitive(Primitive primitive)
    {
        m_Primitive = primitive;
        m_Source = VertexSource::None;
        m_Ranges.clear();
        m_Elements.clear();
        m_ElementBounds = {};
        m_InlineWords.clear();
        m_ImmediateVertices.clear();
    }

    void GPU::endPrimitive()
    {
        draw();
        m_Primitive = Primitive::None;
        m_Source = VertexSource::None;
    }

    void GPU::drawArrays(Primitive primitive, std::uint32_t first, std::uint32_t count)
    {
        if (count == 0)
        {
            return;
        }
        beginPrimitive(primitive);
        m_Source = VertexSource::Arrays;
        m_Ranges.push_back({ first, count });
        endPrimitive();
    }

    void GPU::drawElements(Primitive primitive, std::span<const std::uint16_t> elements)
    {
        if (elements.empty())
        {
            return;
        }
        beginPrimitive(primitive);
        m_Source = VertexSource::Arrays;
        m_ElementBounds = widenIndices(elements, m_Elements);
        endPrimitive();
    }

    void GPU::drawInline(Primitive primitive, std::span<const std::byte> vertices)
    {
        if (vertices.empty())
        {
            return;
        }
        beginPrimitive(primitive);
        m_Source = VertexSource::Inline;
        m_InlineVertices = vertices;
        endPrimitive();
        m_InlineVertices = {};
    }

    void GPU::addImmediateVertex()
    {
        if (m_Primitive == Primitive::None || (m_Source != VertexSource::None && m_Source != VertexSource::Immediate))
        {
            return;
        }
        m_Source = VertexSource::Immediate;
        const auto& attributes = m_Kelvin.inlineAttributes();
        m_ImmediateVertices.insert(m_ImmediateVertices.end(), attributes.begin(), attributes.end());
    }

    FragmentShaderKey GPU::fragmentKey() const
    {
        using namespace kelvin;
        FragmentShaderKey key;
        key.CombinerControl = m_Kelvin.value(SetCombinerControl);
        for (std::uint32_t i = 0; i < shader::nv2a::CombinerStages; i++)
        {
            key.ColorInputs[i] = m_Kelvin.value(SetCombinerColorInput + i * 4);
            key.ColorOutputs[i] = m_Kelvin.value(SetCombinerColorOutput + i * 4);
            key.AlphaInputs[i] = m_Kelvin.value(SetCombinerAlphaInput + i * 4);
            key.AlphaOutputs[i] = m_Kelvin.value(SetCombinerAlphaOutput + i * 4);
        }
        // Stages past the count change nothing.
        for (std::uint32_t i = std::min<std::uint32_t>(key.CombinerControl & 0xFF, shader::nv2a::CombinerStages); i < shader::nv2a::CombinerStages; i++)
        {
            key.ColorInputs[i] = key.ColorOutputs[i] = key.AlphaInputs[i] = key.AlphaOutputs[i] = 0;
        }
        key.FinalInputs0 = m_Kelvin.value(SetCombinerSpecularFogCW0);
        key.FinalInputs1 = m_Kelvin.value(SetCombinerSpecularFogCW1);
        key.StageProgram = m_Kelvin.value(SetShaderStageProgram);
        key.OtherStageInput = m_Kelvin.value(SetShaderOtherStageInput);
        key.DotMapping = m_Kelvin.value(SetDotRGBMapping);
        key.ClipPlaneMode = m_Kelvin.value(SetShaderClipPlaneMode);
        key.AlphaTest = m_Kelvin.value(SetAlphaTestEnable) != 0;
        key.AlphaFunction = static_cast<std::uint8_t>(key.AlphaTest ? m_Kelvin.value(SetAlphaFunc) & 7 : 7);
        key.FlatShading = m_Kelvin.value(SetShadeMode) == 0x1D00;
        key.TwoSidedLighting = m_Kelvin.value(SetTwoSideLightEnable) != 0;
        return key;
    }

    void GPU::fillFragmentConstants(shader::nv2a::FragmentConstants& constants) const
    {
        using namespace kelvin;
        for (std::uint32_t i = 0; i < shader::nv2a::CombinerStages; i++)
        {
            constants.Factor0[i] = colorOf(m_Kelvin.value(SetCombinerFactor0 + i * 4));
            constants.Factor1[i] = colorOf(m_Kelvin.value(SetCombinerFactor1 + i * 4));
        }
        constants.FinalFactor[0] = colorOf(m_Kelvin.value(SetSpecularFogFactor));
        constants.FinalFactor[1] = colorOf(m_Kelvin.value(SetSpecularFogFactor + 4));
        // Red in the low byte.
        const std::uint32_t fog = m_Kelvin.value(SetFogColor);
        constants.FogColor = { static_cast<float>(fog & 0xFF) / 255.0f, static_cast<float>(fog >> 8 & 0xFF) / 255.0f, static_cast<float>(fog >> 16 & 0xFF) / 255.0f,
                               static_cast<float>(fog >> 24) / 255.0f };
        constants.AlphaReference = { static_cast<float>(m_Kelvin.value(SetAlphaRef) & 0xFF), 0.0f, 0.0f, 0.0f };
        for (std::uint32_t i = 0; i < shader::nv2a::TextureStages; i++)
        {
            const std::uint32_t base = i * TextureStride;
            for (std::uint32_t j = 0; j < 4; j++)
            {
                constants.BumpMatrix[i][j] = m_Kelvin.floatValue(SetTextureBumpEnvMatrix + base + j * 4);
            }
            constants.BumpLuminance[i] = { m_Kelvin.floatValue(SetTextureBumpEnvScale + base), m_Kelvin.floatValue(SetTextureBumpEnvOffset + base), 0.0f, 0.0f };
        }
    }

    void GPU::fillVertexConstants(shader::nv2a::VertexConstants& constants) const
    {
        constants.Constants = m_Kelvin.constants();
        constants.InlineAttributes = m_Kelvin.inlineAttributes();
        const float depthMaximum = m_Zeta.Format == ZetaFormat::Z16 ? 65535.0f : 16777215.0f;
        constants.Surface = { static_cast<float>(m_PassSize.Width), static_cast<float>(m_PassSize.Height), 1.0f / depthMaximum, 0.0f };
        constants.Fog = { m_Kelvin.floatValue(kelvin::SetFogParams), m_Kelvin.floatValue(kelvin::SetFogParams + 4), 0.0f, 0.0f };
    }

    void GPU::resampleTarget(std::uint32_t stage, render::Extent source, FragmentShaderKey& key, shader::nv2a::FragmentConstants& constants) const
    {
        const TargetResampling policy = m_TargetResampling.load(std::memory_order_relaxed);
        if (!policy || m_Scale == 1.0f || m_Color.Format == ColorFormat::None || m_Color.Memory.Width == 0 || m_Color.Memory.Height == 0 || source.Width == 0 || source.Height == 0)
        {
            return;
        }
        const float scale = static_cast<float>(scaled(source).Width) / static_cast<float>(source.Width);
        const TargetRead read{
            .SourceWidth = source.Width,
            .SourceHeight = source.Height,
            .DestinationWidth = m_Color.Memory.Width,
            .DestinationHeight = m_Color.Memory.Height,
            .SceneWidth = m_BackBufferSize.Width,
            .SceneHeight = m_BackBufferSize.Height,
            .Scale = scale,
        };
        ResampleKernel kernel;
        if (!policy(read, kernel) || !(kernel.Footprint > 0.0f) || !(kernel.Density > 0.0f))
        {
            return;
        }
        // Taps along each axis: Density a rendered pixel over the footprint.
        constexpr float MostTaps = 32.0f;
        const float taps = std::clamp(std::ceil(kernel.Footprint * scale * kernel.Density), 1.0f, MostTaps);
        if (taps == 1.0f)
        {
            return;
        }
        constants.TextureSpread[stage] = { kernel.Footprint / (taps * static_cast<float>(source.Width)), kernel.Footprint / (taps * static_cast<float>(source.Height)), taps, 0.0f };
        key.BoxTaps |= static_cast<std::uint8_t>(1u << stage);
    }

    void GPU::bindTextures(render::DrawCall& call, FragmentShaderKey& key, shader::nv2a::FragmentConstants& constants)
    {
        using namespace kelvin;
        const std::uint64_t frame = m_Renderer.frameIndex();
        takeMaterials();
        for (std::uint32_t stage = 0; stage < shader::nv2a::TextureStages; stage++)
        {
            const std::uint32_t base = stage * TextureStride;
            const std::uint32_t control0 = m_Kelvin.value(SetTextureControl0 + base);
            constants.TextureScale[stage] = { 1.0f, 1.0f, 1.0f, 1.0f };
            constants.TextureSpread[stage] = { 0.0f, 0.0f, 1.0f, 0.0f };
            key.Textures[stage] = TextureKind::None;
            if (!shader::nv2a::stageSamples(shader::nv2a::stageMode(key.StageProgram, stage)))
            {
                continue;
            }
            const TextureStageState state{
                .Address = PhysicalWindow + (m_Kelvin.value(SetTextureOffset + base) & 0x7FFFFFFF),
                .Format = m_Kelvin.value(SetTextureFormat + base),
                .Control1 = m_Kelvin.value(SetTextureControl1 + base),
                .ImageRect = m_Kelvin.value(SetTextureImageRect + base),
                .Palette = m_Kelvin.value(SetTexturePalette + base),
            };
            const std::optional<TextureFormatInfo> info = textureFormatInfo(state.Format >> 8 & 0xFF);
            const bool linear = info && info->Layout == TextureLayout::Linear;
            const bool cube = state.Format & 0x4;
            const bool volume = (state.Format >> 4 & 0xF) == 3;
            render::TextureBinding& binding = call.Textures[stage];
            binding.Type = cube ? render::TextureType::Cube : volume ? render::TextureType::Volume
                                                                     : render::TextureType::Texture2D;
            TextureKind kind = cube ? TextureKind::Cube : volume ? TextureKind::Volume
                                                      : linear   ? TextureKind::Texel2D
                                                                 : TextureKind::Normalized2D;
            render::Extent size{ state.ImageRect >> 16, state.ImageRect & 0xFFFF };
            std::uint32_t levels = 1;
            bool materialLevels = false;
            const auto material = binding.Type == render::TextureType::Texture2D ? m_Materials.find(state.Address) : m_Materials.end();
            if (control0 >> 30 & 1 && material != m_Materials.end())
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
                if (const TargetKey* target = binding.Type == render::TextureType::Texture2D ? surfaceAt(state.Address, depth) : nullptr)
                {
                    // The title draws into the texture's memory: sample what it drew.
                    binding.Target = m_Targets.at(*target).Handle;
                    size = { target->Width, target->Height };
                    if (!depth && target->Address != m_Color.Memory.Address)
                    {
                        resampleTarget(stage, size, key, constants);
                    }
                }
                else
                {
                    const CachedTexture cached = m_Textures.texture(state, frame);
                    binding.Texture = cached.Texture;
                    if (cached.Texture)
                    {
                        kind = cached.Kind;
                        size = cached.Size;
                    }
                    levels = std::max(state.Format >> 16 & 0xF, 1u);
                }
            }
            binding.Sampler = samplerOf(m_Kelvin, stage, levels);
            if (materialLevels)
            {
                binding.Sampler.Mipmap = render::MipmapMode::Linear;
            }
            key.Textures[stage] = kind;
            key.AlphaKill |= static_cast<std::uint8_t>((control0 >> 2 & 1) << stage);
            if (kind == TextureKind::Texel2D && size.Width && size.Height)
            {
                constants.TextureScale[stage] = { 1.0f / static_cast<float>(size.Width), 1.0f / static_cast<float>(size.Height), 1.0f, 1.0f };
            }
        }
    }

    void GPU::fillState(render::DrawCall& call) const
    {
        using namespace kelvin;
        render::BlendState& blend = call.Pipeline.Blend;
        blend.Enable = m_Kelvin.value(SetBlendEnable) != 0;
        blend.SourceColor = blend.SourceAlpha = blendFactor(m_Kelvin.value(SetBlendFuncSFactor));
        blend.DestinationColor = blend.DestinationAlpha = blendFactor(m_Kelvin.value(SetBlendFuncDFactor));
        blend.ColorOperation = blend.AlphaOperation = blendOperation(m_Kelvin.value(SetBlendEquation));
        const std::uint32_t mask = m_Kelvin.value(SetColorMask);
        blend.WriteMask = static_cast<std::uint8_t>((mask >> 16 & 1) | (mask >> 8 & 1) << 1 | (mask & 1) << 2 | (mask >> 24 & 1) << 3);
        call.Pipeline.ColorFormat = m_PassColor ? render::Format::BGRA8 : render::Format::Unknown;
        call.Pipeline.DepthFormat = m_PassDepth ? (m_Zeta.Format == ZetaFormat::Z16 ? render::Format::Depth16 : render::Format::Depth24Stencil8) : render::Format::Unknown;

        render::DrawState& state = call.State;
        state.DepthTest = m_PassDepth && m_Kelvin.value(SetDepthTestEnable) != 0;
        state.DepthWrite = state.DepthTest && m_Kelvin.value(SetDepthMask) != 0;
        state.DepthCompare = compareOperation(m_Kelvin.value(SetDepthFunc));
        state.Stencil = {
            .Enable = m_PassDepth && m_Kelvin.value(SetStencilTestEnable) != 0,
            .Fail = stencilOperation(m_Kelvin.value(SetStencilOpFail)),
            .DepthFail = stencilOperation(m_Kelvin.value(SetStencilOpZFail)),
            .Pass = stencilOperation(m_Kelvin.value(SetStencilOpZPass)),
            .Compare = compareOperation(m_Kelvin.value(SetStencilFunc)),
            .Reference = static_cast<std::uint8_t>(m_Kelvin.value(SetStencilFuncRef)),
            .CompareMask = static_cast<std::uint8_t>(m_Kelvin.value(SetStencilFuncMask)),
            .WriteMask = static_cast<std::uint8_t>(m_Kelvin.value(SetStencilMask)),
        };
        if (m_Kelvin.value(SetCullFaceEnable))
        {
            switch (m_Kelvin.value(SetCullFace))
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
        state.Front = m_Kelvin.value(SetFrontFace) == 0x900 ? render::FrontFace::Clockwise : render::FrontFace::CounterClockwise;
        state.DepthBias = m_Kelvin.value(SetPolyOffsetFillEnable) != 0;
        state.DepthBiasConstant = m_Kelvin.floatValue(SetPolygonOffsetBias);
        state.DepthBiasSlope = m_Kelvin.floatValue(SetPolygonOffsetScaleFactor);
        state.BlendConstant = colorOf(m_Kelvin.value(SetBlendColor));
        state.Viewport = { 0, 0, m_PassTargetSize.Width, m_PassTargetSize.Height };
        state.Scissor = state.Viewport;
    }

    void GPU::draw()
    {
        using namespace kelvin;
        const std::optional<render::Topology> topology = topologyOf(m_Primitive);
        if (!topology || m_Source == VertexSource::None)
        {
            return;
        }
        // As the console compares it: what passes always and writes nothing needs no depth.
        const bool depthTest = m_Kelvin.value(SetDepthTestEnable) != 0 && (m_Kelvin.value(SetDepthMask) != 0 || compareOperation(m_Kelvin.value(SetDepthFunc)) != render::CompareOperation::Always);
        // Stencil is drawn at the interface's size where its own holds the surface's.
        const bool stencil = m_Kelvin.value(SetStencilTestEnable) != 0;
        selectDensity(depthTest || (stencil && !interfaceStencil()), false);
        if (stencil && m_Renderer.inPass() && !m_PassDepth && m_PassColorEntry && m_PassColorEntry->Interface)
        {
            // Opened before the interface drew with stencil.
            m_Renderer.endPass();
        }
        beginPass();
        if (!m_Renderer.inPass())
        {
            return;
        }

        // The vertex shader's code, without the arrays, which decide which attributes it reads
        // from them.
        VertexShaderKey vertexKey;
        vertexKey.Program = (m_Kelvin.value(SetTransformExecutionMode) & 3) == 2;
        if (vertexKey.Program)
        {
            vertexKey.Instructions = shader::nv2a::vertexProgram(m_Kelvin.program(), m_Kelvin.value(SetTransformProgramStart));
        }
        vertexKey.FlatShading = m_Kelvin.value(SetShadeMode) == 0x1D00;
        if (m_Kelvin.value(SetFogEnable))
        {
            switch (m_Kelvin.value(SetFogMode))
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
                switch (m_Kelvin.value(SetFogGenMode))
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
                vertexKey.TextureMatrices |= static_cast<std::uint8_t>((m_Kelvin.value(SetTextureMatrixEnable + i * 4) != 0) << i);
            }
        }
        const std::uint16_t inputs = shader::nv2a::vertexShaderInputs(vertexKey);

        // The vertices.
        render::DrawCall call;
        call.Pipeline.PrimitiveTopology = *topology;
        std::uint32_t first = 0;
        std::uint32_t last = 0;
        bool indexed = needsRewrite(m_Primitive);
        m_Sequence.clear();
        if (m_Source == VertexSource::Arrays)
        {
            // The vertices the indices span, from the bounds gathered with them.
            IndexBounds bounds;
            if (!m_Elements.empty())
            {
                indexed = true;
                bounds = m_ElementBounds;
                // The elements are gathered again for the next primitive.
                m_Sequence.swap(m_Elements);
            }
            else if (m_Ranges.size() == 1 && !indexed)
            {
                first = m_Ranges.front().First;
                last = first + m_Ranges.front().Count - 1;
            }
            else
            {
                indexed = true;
                for (const ArrayRange& range : m_Ranges)
                {
                    for (std::uint32_t i = 0; i < range.Count; i++)
                    {
                        m_Sequence.push_back(range.First + i);
                    }
                    bounds.add({ range.First, range.First + range.Count - 1 });
                }
            }
            if (indexed)
            {
                if (m_Sequence.empty() || bounds.empty())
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
                bjit::Address Start;
                bjit::Address Base = 0;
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
                attributeLayout(m_Kelvin, attribute, array.Layout);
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
                const bjit::Address base = enabled[group].Start;
                const std::uint32_t stride = enabled[group].Layout.Stride;
                std::uint32_t end = group;
                std::size_t bytes = 0;
                for (; end < enabled.size(); end++)
                {
                    const ArrayAttribute& member = enabled[end];
                    const bjit::Address offset = member.Start - base;
                    if (end != group && (member.Layout.Stride != stride || offset >= stride))
                    {
                        break;
                    }
                    bytes = std::max(bytes, offset + std::size_t{ last - first } * stride + member.Layout.ReadBytes);
                }
                if (const std::byte* data = physical(base, bytes))
                {
                    const std::uint8_t binding = call.Pipeline.BindingCount++;
                    call.Pipeline.Bindings[binding] = { stride };
                    call.Vertices[binding] = { data, bytes };
                    // The array from its first vertex, where a copy of it can stand in.
                    const bjit::Address array = base - first * stride;
                    if (array <= base && physical(array, base - array + bytes))
                    {
                        if (const auto cached = m_Vertices.buffer(array, base, bytes, m_Renderer.frameIndex()))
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
        else if (m_Source == VertexSource::Inline)
        {
            // Each enabled attribute in order, packed.
            std::array<std::uint32_t, Attributes> offsets{};
            std::array<AttributeLayout, Attributes> layouts{};
            std::uint32_t stride = 0;
            for (std::uint32_t attribute = 0; attribute < Attributes; attribute++)
            {
                attributeLayout(m_Kelvin, attribute, layouts[attribute]);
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
            std::span<const std::byte> data = m_InlineVertices;
            std::size_t bytes = data.size();
            if (data.empty() || overrun)
            {
                // The words, with room past the last vertex: title memory there may not
                // be there to read.
                if (!data.empty())
                {
                    m_InlineWords.resize((bytes + 3) / 4);
                    std::memcpy(m_InlineWords.data(), data.data(), bytes);
                }
                else
                {
                    bytes = m_InlineWords.size() * 4;
                }
                m_InlineWords.resize((bytes + overrun + 3) / 4);
                data = std::as_bytes(std::span(m_InlineWords)).first(bytes + overrun);
            }
            const std::uint32_t vertices = static_cast<std::uint32_t>(bytes / stride);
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
            call.Count = vertices;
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
            call.Vertices[0] = std::as_bytes(std::span(m_ImmediateVertices));
            call.Count = static_cast<std::uint32_t>(m_ImmediateVertices.size() / Attributes);
        }
        if (call.Count == 0)
        {
            return;
        }
        if (indexed)
        {
            if (m_Sequence.empty())
            {
                for (std::uint32_t i = 0; i < call.Count; i++)
                {
                    m_Sequence.push_back(first + i);
                }
            }
            rewritePrimitive(m_Primitive, m_Sequence, m_Indices);
            for (std::uint32_t& index : m_Indices)
            {
                index -= first;
            }
            call.Indices = std::as_bytes(std::span(m_Indices));
            call.WideIndices = true;
            call.Count = static_cast<std::uint32_t>(m_Indices.size());
            if (call.Count == 0)
            {
                return;
            }
        }

        // Shaders, textures, state and uniforms.
        FragmentShaderKey fragmentKey = this->fragmentKey();
        bindTextures(call, fragmentKey, m_FragmentConstants);
        // A texture over a surface drawn as the other view ends the pass to convert it.
        beginPass();
        if (!m_Renderer.inPass())
        {
            return;
        }
        const ShaderCache::Shaders vertexShaders = m_Shaders.vertexShader(vertexKey);
        const ShaderCache::Shaders fragmentShaders = m_Shaders.fragmentShader(fragmentKey);
        call.Pipeline.VertexShader = vertexShaders.Specialized;
        call.Pipeline.FragmentShader = fragmentShaders.Specialized;
        if (!call.Pipeline.VertexShader || !call.Pipeline.FragmentShader)
        {
            return;
        }
        fillState(call);
        if (vertexShaders.General && fragmentShaders.General)
        {
            fillFallback(call, vertexShaders, fragmentShaders);
        }
        const std::uint64_t version = mix(m_Kelvin.vertexUniformGeneration(), m_PassGeneration);
        if (version != m_VertexConstantsVersion)
        {
            fillVertexConstants(m_VertexConstants);
            m_VertexConstantsVersion = version;
        }
        call.VertexUniforms = { std::as_bytes(std::span(&m_VertexConstants, 1)), version };
        fillFragmentConstants(m_FragmentConstants);
        call.FragmentUniforms = { std::as_bytes(std::span(&m_FragmentConstants, 1)), 0 };
        m_Renderer.draw(call);
        noteWrites(call.Pipeline.ColorFormat != render::Format::Unknown && call.Pipeline.Blend.WriteMask != 0, (call.State.DepthTest && call.State.DepthWrite) || call.State.Stencil.Enable);
        if (call.State.Stencil.Enable && call.State.Stencil.WriteMask != 0)
        {
            if (m_PassDepth == m_InterfaceZeta)
            {
                m_InterfaceStencilAhead = true;
            }
            else if (m_PassDepthEntry)
            {
                if (m_InterfaceStencilAhead && !std::exchange(m_ReportedStencilBehind, true))
                {
                    logLine("nv2a: scene stencil drawn behind the interface's");
                }
                m_PassDepthEntry->Stencil.reset();
                m_InterfaceStencil = false;
                m_InterfaceStencilAhead = false;
            }
        }
    }
}
