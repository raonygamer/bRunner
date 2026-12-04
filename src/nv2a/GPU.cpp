#include "nv2a/GPU.hpp"

#include "Log.hpp"
#include "shader/nv2a/DisplayShaders.hpp"

#include <algorithm>

namespace blackout::nv2a
{
    namespace
    {
        // The XDK binds the 3D class to subchannel 0.
        constexpr std::uint32_t s_KelvinSubchannel = 0;

        // Every color format renders into 8-bit channels for now; R5G6B5 and the 1555
        // formats gain precision, B8 and G8B8 waste space.
        render::Format renderFormat(ColorFormat)
        {
            return render::Format::BGRA8;
        }

        render::Format renderFormat(ZetaFormat format)
        {
            return format == ZetaFormat::Z16 ? render::Format::Depth16 : render::Format::Depth24Stencil8;
        }

        bool hasMemory(const SurfaceMemory& memory)
        {
            return memory.Address != 0 && memory.Width != 0 && memory.Height != 0;
        }
    }

    std::size_t GPU::TargetKeyHash::operator()(const TargetKey& key) const noexcept
    {
        std::size_t hash = key.Address;
        hash = hash * 0x9E3779B97F4A7C15ull ^ (std::size_t(key.Width) << 32 | key.Height);
        return hash * 0x9E3779B97F4A7C15ull ^ key.Format;
    }

    GPU::GPU(render::Renderer& renderer, const std::filesystem::path& cacheDirectory) :
        m_Renderer(renderer),
        m_Shaders(renderer, cacheDirectory.empty() ? std::filesystem::path() : cacheDirectory / "nv2a-shader-keys.bin"),
        m_Textures(renderer)
    {
    }

    GPU::~GPU()
    {
        m_Renderer.endPass();
        if (m_DisplayTarget)
        {
            m_Renderer.destroyTarget(m_DisplayTarget);
        }
        if (m_GammaTexture)
        {
            m_Renderer.destroyTexture(m_GammaTexture);
        }
        for (const render::ShaderHandle shader : { m_DisplayVertexShader, m_GammaFragmentShader })
        {
            if (shader)
            {
                m_Renderer.destroyShader(shader);
            }
        }
        for (const auto& [key, handle] : m_Targets)
        {
            m_Renderer.destroyTarget(handle);
        }
    }

    DecodeResult GPU::execute(std::span<const std::uint32_t> words)
    {
        return decodeMethods(words, *this);
    }

    void GPU::method(std::uint32_t subchannel, std::uint32_t method, std::uint32_t value)
    {
        if (subchannel != s_KelvinSubchannel)
        {
            if (!m_ReportedSubchannel)
            {
                logLine("nv2a: methods of subchannel {} are ignored (method {:#06x})", subchannel, method);
                m_ReportedSubchannel = true;
            }
            return;
        }
        if (m_Kelvin.store(method, value) == Kelvin::Effect::Vertex)
        {
            addImmediateVertex();
            return;
        }
        switch (method)
        {
        case kelvin::SetBeginEnd:
            if (value == 0)
            {
                endPrimitive();
            }
            else
            {
                beginPrimitive(static_cast<Primitive>(value));
            }
            break;
        case kelvin::DrawArrays:
            if (m_Primitive != Primitive::None && (m_Source == VertexSource::None || m_Source == VertexSource::Arrays))
            {
                m_Source = VertexSource::Arrays;
                const std::uint32_t first = value & 0xFFFFFF;
                const std::uint32_t count = (value >> 24) + 1;
                // Consecutive ranges join.
                if (!m_Ranges.empty() && m_Ranges.back().First + m_Ranges.back().Count == first)
                {
                    m_Ranges.back().Count += count;
                }
                else
                {
                    m_Ranges.push_back({ first, count });
                }
            }
            break;
        case kelvin::ArrayElement16:
            if (m_Primitive != Primitive::None && (m_Source == VertexSource::None || m_Source == VertexSource::Arrays))
            {
                m_Source = VertexSource::Arrays;
                m_Elements.push_back(value & 0xFFFF);
                m_Elements.push_back(value >> 16);
            }
            break;
        case kelvin::ArrayElement32:
            if (m_Primitive != Primitive::None && (m_Source == VertexSource::None || m_Source == VertexSource::Arrays))
            {
                m_Source = VertexSource::Arrays;
                m_Elements.push_back(value);
            }
            break;
        case kelvin::InlineArray:
            if (m_Primitive != Primitive::None && (m_Source == VertexSource::None || m_Source == VertexSource::Inline))
            {
                m_Source = VertexSource::Inline;
                m_InlineWords.push_back(value);
            }
            break;
        case kelvin::ClearSurface:
            clearFromMethods();
            break;
        default:
            break;
        }
    }

    render::TargetHandle GPU::target(const TargetKey& key, render::Format format)
    {
        if (const auto it = m_Targets.find(key); it != m_Targets.end())
        {
            return it->second;
        }
        const render::TargetDescription description{
            .Size = { key.Width, key.Height },
            .PixelFormat = format,
            .TitleAddress = key.Address,
        };
        const render::TargetHandle handle = m_Renderer.createTarget(description);
        if (!handle)
        {
            logLine("nv2a: no render target for the surface at {:#010x} ({}x{})", key.Address, key.Width, key.Height);
        }
        // Failures are kept too, so that they are not retried at every draw.
        m_Targets.emplace(key, handle);
        return handle;
    }

    const GPU::TargetKey* GPU::targetAt(bjit::Address address) const
    {
        for (const auto& [key, handle] : m_Targets)
        {
            if (key.Address == address && key.Format < 0x100 && handle)
            {
                return &key;
            }
        }
        return nullptr;
    }

    render::TargetHandle GPU::colorTarget(const ColorSurface& surface)
    {
        if (surface.Format == ColorFormat::None || !hasMemory(surface.Memory))
        {
            return {};
        }
        // Color formats all render into the same format, so the surface's format does not
        // tell its targets apart: the title's color surface and the methods' view of it are
        // one target.
        const TargetKey key{ surface.Memory.Address, surface.Memory.Width, surface.Memory.Height, 0 };
        return target(key, renderFormat(surface.Format));
    }

    render::TargetHandle GPU::zetaTarget(const ZetaSurface& surface)
    {
        if (surface.Format == ZetaFormat::None || !hasMemory(surface.Memory))
        {
            return {};
        }
        // Zeta formats are kept apart from color ones at the same address.
        const TargetKey key{ surface.Memory.Address, surface.Memory.Width, surface.Memory.Height, 0x100u | static_cast<std::uint32_t>(surface.Format) };
        return target(key, renderFormat(surface.Format));
    }

    void GPU::setSurfaces(const ColorSurface& color, const ZetaSurface& zeta)
    {
        if (color == m_Color && zeta == m_Zeta)
        {
            return;
        }
        m_Renderer.endPass();
        m_Color = color;
        m_Zeta = zeta;
    }

    void GPU::beginPass()
    {
        if (m_Renderer.inPass())
        {
            return;
        }
        const render::TargetHandle color = colorTarget(m_Color);
        const render::TargetHandle depth = zetaTarget(m_Zeta);
        // A pass covers what both its targets have.
        render::Extent size;
        if (color && depth)
        {
            size = { std::min(m_Color.Memory.Width, m_Zeta.Memory.Width), std::min(m_Color.Memory.Height, m_Zeta.Memory.Height) };
        }
        else if (color)
        {
            size = { m_Color.Memory.Width, m_Color.Memory.Height };
        }
        else if (depth)
        {
            size = { m_Zeta.Memory.Width, m_Zeta.Memory.Height };
        }
        else
        {
            return;
        }
        m_PassGeneration++;
        m_PassColor = color;
        m_PassDepth = depth;
        m_PassSize = size;
        m_Renderer.beginPass(color, depth, size, color && m_Color.Memory.Address == m_BackBuffer);
    }

    void GPU::clear(const ClearRequest& request)
    {
        beginPass();
        if (!m_Renderer.inPass())
        {
            return;
        }
        render::ClearValues values{
            .Color = request.Color,
            .Depth = request.Depth,
            .Stencil = request.Stencil,
            .DepthValue = request.DepthValue,
            .StencilValue = request.StencilValue,
            .Area = request.Area,
        };
        // A8R8G8B8 to red, green, blue and alpha.
        for (int channel = 0; channel < 3; channel++)
        {
            values.ColorValue[channel] = static_cast<float>(request.ColorValue >> (16 - channel * 8) & 0xFF) / 255.0f;
        }
        values.ColorValue[3] = static_cast<float>(request.ColorValue >> 24) / 255.0f;
        m_Renderer.clear(values);
    }

    void GPU::clearFromMethods()
    {
        using namespace kelvin;
        const std::uint32_t flags = m_Kelvin.value(ClearSurface);
        const std::uint32_t zeta = m_Kelvin.value(SetZStencilClearValue);
        const std::uint32_t horizontal = m_Kelvin.value(SetClearRectHorizontal);
        const std::uint32_t vertical = m_Kelvin.value(SetClearRectVertical);
        const bool wide = m_Zeta.Format != ZetaFormat::Z16;
        const std::uint32_t left = horizontal & 0xFFFF;
        const std::uint32_t top = vertical & 0xFFFF;
        const std::uint32_t right = horizontal >> 16;
        const std::uint32_t bottom = vertical >> 16;
        clear({
            .Color = (flags & 0xF0) != 0,
            .Depth = (flags & 0x1) != 0,
            .Stencil = (flags & 0x2) != 0 && wide,
            .ColorValue = m_Kelvin.value(SetColorClearValue),
            .DepthValue = wide ? static_cast<float>(zeta >> 8) / 16777215.0f : static_cast<float>(zeta & 0xFFFF) / 65535.0f,
            .StencilValue = static_cast<std::uint8_t>(zeta & 0xFF),
            // The maximum is inclusive.
            .Area = { static_cast<std::int32_t>(left), static_cast<std::int32_t>(top), right >= left ? right - left + 1 : 0, bottom >= top ? bottom - top + 1 : 0 },
        });
    }

    void GPU::setGammaRamp(std::span<const std::uint8_t, GammaEntries> red, std::span<const std::uint8_t, GammaEntries> green, std::span<const std::uint8_t, GammaEntries> blue)
    {
        static_assert(GammaEntries == shader::nv2a::DisplayRampEntries);
        std::array<std::uint8_t, GammaEntries * 4> texels;
        bool identity = true;
        for (std::uint32_t entry = 0; entry < GammaEntries; entry++)
        {
            texels[entry * 4 + 0] = blue[entry];
            texels[entry * 4 + 1] = green[entry];
            texels[entry * 4 + 2] = red[entry];
            texels[entry * 4 + 3] = 0xFF;
            identity = identity && red[entry] == entry && green[entry] == entry && blue[entry] == entry;
        }
        if (texels == m_GammaTexels && identity == m_GammaIdentity)
        {
            return;
        }
        m_GammaTexels = texels;
        m_GammaIdentity = identity;
        m_GammaChanged = true;
    }

    render::TargetHandle GPU::applyGamma(render::TargetHandle source, render::Extent size)
    {
        if (m_GammaFailed)
        {
            return {};
        }
        if (!m_GammaTexture)
        {
            m_DisplayVertexShader = m_Renderer.createShader(render::ShaderStage::Vertex, shader::nv2a::writeDisplayVertexShader());
            m_GammaFragmentShader = m_Renderer.createShader(render::ShaderStage::Fragment, shader::nv2a::writeGammaFragmentShader());
            m_GammaTexture = m_Renderer.createTexture({ .Size = { GammaEntries, 1 } });
            if (!m_DisplayVertexShader || !m_GammaFragmentShader || !m_GammaTexture)
            {
                // The frame is still shown, without its ramp.
                logLine("nv2a: the renderer cannot apply the gamma ramp");
                m_GammaFailed = true;
                return {};
            }
            m_GammaChanged = true;
        }
        if (m_GammaChanged)
        {
            m_Renderer.updateTexture(m_GammaTexture, 0, 0, std::as_bytes(std::span(m_GammaTexels)), GammaEntries * 4);
            m_GammaChanged = false;
        }
        if (!m_DisplayTarget || m_DisplaySize != size)
        {
            if (m_DisplayTarget)
            {
                m_Renderer.destroyTarget(m_DisplayTarget);
            }
            m_DisplaySize = size;
            m_DisplayTarget = m_Renderer.createTarget({ .Size = size, .PixelFormat = render::Format::BGRA8 });
            if (!m_DisplayTarget)
            {
                logLine("nv2a: no display target ({}x{}) for the gamma ramp", size.Width, size.Height);
                m_GammaFailed = true;
                return {};
            }
        }

        render::DrawCall call;
        call.Pipeline.VertexShader = m_DisplayVertexShader;
        call.Pipeline.FragmentShader = m_GammaFragmentShader;
        call.Pipeline.ColorFormat = render::Format::BGRA8;
        call.State.Viewport = { 0, 0, size.Width, size.Height };
        call.State.Scissor = call.State.Viewport;
        call.Count = 3;
        // The source is shown pixel for pixel, and the ramp looked up entry by entry.
        const render::SamplerDescription exact{
            .Minify = render::Filter::Nearest,
            .Magnify = render::Filter::Nearest,
            .U = render::AddressMode::ClampToEdge,
            .V = render::AddressMode::ClampToEdge,
            .W = render::AddressMode::ClampToEdge,
        };
        render::TextureBinding& shownSlot = call.Textures[shader::nv2a::DisplaySourceBinding - render::binding::FirstTexture];
        shownSlot.Target = source;
        shownSlot.Sampler = exact;
        render::TextureBinding& rampSlot = call.Textures[shader::nv2a::DisplayRampBinding - render::binding::FirstTexture];
        rampSlot.Texture = m_GammaTexture;
        rampSlot.Sampler = exact;
        m_Renderer.beginPass(m_DisplayTarget, {}, size, false);
        m_Renderer.draw(call);
        m_Renderer.endPass();
        return m_DisplayTarget;
    }

    void GPU::present(const ColorSurface& source)
    {
        const render::Extent size{ source.Memory.Width, source.Memory.Height };
        render::TargetHandle shown = colorTarget(source);
        if (shown && !m_GammaIdentity)
        {
            m_Renderer.endPass();
            if (const render::TargetHandle corrected = applyGamma(shown, size))
            {
                shown = corrected;
            }
        }
        m_Renderer.present(shown, size);
        m_Textures.sweep(m_Renderer.frameIndex());
    }
}
