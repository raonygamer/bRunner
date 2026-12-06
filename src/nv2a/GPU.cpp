#include <brunner/nv2a/GPU.hpp>

#include "Log.hpp"
#include <brunner/shader/nv2a/DisplayShaders.hpp>
#include <brunner/shader/nv2a/SurfaceShaders.hpp>

#include <algorithm>
#include <cmath>

namespace brunner::nv2a
{
    namespace
    {
        // The XDK binds the 3D class to subchannel 0.
        constexpr std::uint32_t KelvinSubchannel = 0;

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

        // Zeta targets' keys mark their format above color ones', so that the two views of
        // the same memory are told apart.
        constexpr std::uint32_t ZetaKey = 0x100;
        constexpr std::uint32_t Z24S8Key = ZetaKey | static_cast<std::uint32_t>(ZetaFormat::Z24S8);
        // The least scale a render height gives, and how far one must move to be taken.
        constexpr float LeastScale = 0.1f;
        constexpr float ScaleTolerance = 1e-4f;
    }

    render::Extent GPU::scaled(render::Extent size) const noexcept
    {
        if (m_Scale == 1.0f)
        {
            return size;
        }
        return {
            std::max(1u, static_cast<std::uint32_t>(std::lround(static_cast<float>(size.Width) * m_Scale))),
            std::max(1u, static_cast<std::uint32_t>(std::lround(static_cast<float>(size.Height) * m_Scale))),
        };
    }

    render::Rect GPU::scaledArea(const render::Rect& area) const noexcept
    {
        if (m_PassTargetSize == m_PassSize || m_PassSize.Width == 0 || m_PassSize.Height == 0)
        {
            return area;
        }
        // Each axis on its own: the interface's target need not keep the surface's aspect.
        const auto edge = [](std::int64_t position, std::uint32_t surface, std::uint32_t most)
        {
            const std::int64_t scaledPosition = std::llround(static_cast<double>(position) * most / surface);
            return static_cast<std::int32_t>(std::clamp<std::int64_t>(scaledPosition, 0, most));
        };
        const std::int32_t left = edge(area.X, m_PassSize.Width, m_PassTargetSize.Width);
        const std::int32_t top = edge(area.Y, m_PassSize.Height, m_PassTargetSize.Height);
        const std::int32_t right = edge(std::int64_t{ area.X } + area.Width, m_PassSize.Width, m_PassTargetSize.Width);
        const std::int32_t bottom = edge(std::int64_t{ area.Y } + area.Height, m_PassSize.Height, m_PassTargetSize.Height);
        return { left, top, static_cast<std::uint32_t>(right - left), static_cast<std::uint32_t>(bottom - top) };
    }

    void GPU::dropTargets()
    {
        // The renderer keeps each target until the frames that use it are done.
        for (const auto& [key, entry] : m_Targets)
        {
            for (const render::TargetHandle handle : { entry.Handle, entry.Other })
            {
                if (handle)
                {
                    m_Renderer.destroyTarget(handle);
                }
            }
        }
        m_Targets.clear();
        if (m_InterfaceZeta)
        {
            m_Renderer.destroyTarget(m_InterfaceZeta);
        }
        m_InterfaceZeta = {};
        m_InterfaceZetaSize = {};
        m_InterfaceZetaFor = 0;
        m_InterfaceStencil = false;
        m_InterfaceStencilAhead = false;
        m_StandingIn = 0;
        m_PassColorEntry = nullptr;
        m_PassDepthEntry = nullptr;
        m_PassColor = {};
        m_PassDepth = {};
    }

    void GPU::rescale()
    {
        // Against the back buffer's height, which stays as the title presents surfaces of
        // other sizes, as its films do.
        const std::uint32_t height = m_RenderHeight.load(std::memory_order_relaxed);
        const float wanted = height != 0 && m_BackBufferSize.Height != 0 ? std::max(static_cast<float>(height) / static_cast<float>(m_BackBufferSize.Height), LeastScale) : 1.0f;
        if (std::fabs(wanted - m_Scale) <= ScaleTolerance)
        {
            return;
        }
        logLine("nv2a: surface scale {:.3f}", wanted);
        m_Renderer.endPass();
        dropTargets();
        m_Scale = wanted;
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
        m_Textures(renderer, m_Watch),
        m_Vertices(renderer, m_Watch)
    {
        m_Shaders.setMaterials([this](std::uint32_t material) -> shader::nv2a::MaterialWriter
        {
            const auto it = m_MaterialWriters.find(material);
            return it == m_MaterialWriters.end() ? nullptr : it->second;
        });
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
        for (const auto& [address, material] : m_Materials)
        {
            if (material.Texture)
            {
                m_Renderer.destroyTexture(material.Texture);
            }
        }
        for (const render::ShaderHandle shader : { m_DisplayVertexShader, m_GammaFragmentShader, m_DepthToColorShader, m_ColorToDepthShader, m_CopyShader })
        {
            if (shader)
            {
                m_Renderer.destroyShader(shader);
            }
        }
        dropTargets();
    }

    DecodeResult GPU::execute(std::span<const std::uint32_t> words)
    {
        return decodeMethods(words, *this);
    }

    void GPU::method(std::uint32_t subchannel, std::uint32_t method, std::uint32_t value)
    {
        if (subchannel != KelvinSubchannel)
        {
            if (!m_ReportedSubchannel)
            {
                logLine("nv2a: subchannel {} ignored, method {:#06x}", subchannel, method);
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
                m_ElementBounds.add(value & 0xFFFF);
                m_ElementBounds.add(value >> 16);
            }
            break;
        case kelvin::ArrayElement32:
            if (m_Primitive != Primitive::None && (m_Source == VertexSource::None || m_Source == VertexSource::Arrays))
            {
                m_Source = VertexSource::Arrays;
                m_Elements.push_back(value);
                m_ElementBounds.add(value);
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
            return it->second.Handle;
        }
        const render::TargetDescription description{
            .Size = scaled({ key.Width, key.Height }),
            .PixelFormat = format,
            .TitleAddress = key.Address,
        };
        const render::TargetHandle handle = m_Renderer.createTarget(description);
        if (!handle)
        {
            logLine("nv2a: render target creation failed, surface {:#010x} {}x{}", key.Address, key.Width, key.Height);
        }
        // Failures are kept too, so that they are not retried at every draw.
        m_Targets.emplace(key, TargetEntry{ .Handle = handle, .Size = description.Size });
        return handle;
    }

    const GPU::TargetKey* GPU::surfaceAt(bjit::Address address, bool& depth)
    {
        depth = false;
        const TargetKey* color = nullptr;
        const TargetKey* zeta = nullptr;
        for (const auto& [key, entry] : m_Targets)
        {
            if (key.Address != address || !entry.Handle)
            {
                continue;
            }
            if (key.Format < ZetaKey)
            {
                color = &key;
            }
            else if (key.Format == Z24S8Key)
            {
                zeta = &key;
            }
        }
        if (!zeta)
        {
            return color;
        }
        const TargetEntry& zetaEntry = m_Targets.at(*zeta);
        if (zetaEntry.Written == 0 || (color && m_Targets.at(*color).Written >= zetaEntry.Written))
        {
            return color;
        }
        // The title reads depth it drew as colors: A8R8G8B8 is the color format whose texels
        // are Z24S8's size.
        const TargetKey key{ address, zeta->Width, zeta->Height, 0 };
        const render::TargetHandle handle = target(key, renderFormat(ColorFormat::A8R8G8B8));
        if (!handle || !convertSurface(zetaEntry.Handle, handle, { key.Width, key.Height }, false))
        {
            return color;
        }
        const auto converted = m_Targets.find(key);
        converted->second.Written = zetaEntry.Written;
        depth = true;
        return &converted->first;
    }

    bool GPU::convertSurface(render::TargetHandle source, render::TargetHandle destination, render::Extent size, bool toDepth)
    {
        if (m_ConversionFailed)
        {
            return false;
        }
        if (!m_DepthToColorShader)
        {
            if (!m_DisplayVertexShader)
            {
                m_DisplayVertexShader = m_Renderer.createShader(render::ShaderStage::Vertex, shader::nv2a::writeDisplayVertexShader());
            }
            m_DepthToColorShader = m_Renderer.createShader(render::ShaderStage::Fragment, shader::nv2a::writeDepthToColorShader());
            m_ColorToDepthShader = m_Renderer.createShader(render::ShaderStage::Fragment, shader::nv2a::writeColorToDepthShader());
            if (!m_DisplayVertexShader || !m_DepthToColorShader || !m_ColorToDepthShader)
            {
                // Each view then keeps what was drawn into it alone.
                logLine("nv2a: color/depth surface conversion unsupported");
                m_ConversionFailed = true;
                return false;
            }
        }
        render::DrawCall call;
        call.Pipeline.VertexShader = m_DisplayVertexShader;
        call.Pipeline.FragmentShader = toDepth ? m_ColorToDepthShader : m_DepthToColorShader;
        if (toDepth)
        {
            call.Pipeline.DepthFormat = renderFormat(ZetaFormat::Z24S8);
            // Every texel's depth replaced, whatever the target held.
            call.State.DepthTest = true;
            call.State.DepthWrite = true;
            call.State.DepthCompare = render::CompareOperation::Always;
        }
        else
        {
            call.Pipeline.ColorFormat = renderFormat(ColorFormat::A8R8G8B8);
        }
        const render::Extent target = scaled(size);
        call.State.Viewport = { 0, 0, target.Width, target.Height };
        call.State.Scissor = call.State.Viewport;
        call.Count = 3;
        render::TextureBinding& slot = call.Textures[shader::nv2a::SurfaceSourceBinding - render::binding::FirstTexture];
        slot.Target = source;
        slot.Sampler = {
            .Minify = render::Filter::Nearest,
            .Magnify = render::Filter::Nearest,
            .U = render::AddressMode::ClampToEdge,
            .V = render::AddressMode::ClampToEdge,
            .W = render::AddressMode::ClampToEdge,
        };
        m_Renderer.endPass();
        m_Renderer.beginPass(toDepth ? render::TargetHandle{} : destination, toDepth ? destination : render::TargetHandle{}, target, false);
        m_Renderer.draw(call);
        m_Renderer.endPass();
        return true;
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
        m_PassColorEntry = color ? &m_Targets.at({ m_Color.Memory.Address, m_Color.Memory.Width, m_Color.Memory.Height, 0 }) : nullptr;
        // The interface's target is drawn with its own stencil, where it holds the surface's,
        // and without depth, which stays at the scene's size.
        const bool interface = m_PassColorEntry && m_PassColorEntry->Interface;
        std::optional<std::uint8_t> stencil;
        const render::TargetHandle depth = interface ? interfaceZeta(stencil) : zetaTarget(m_Zeta);
        m_PassDepthEntry = depth && !interface ? &m_Targets.at({ m_Zeta.Memory.Address, m_Zeta.Memory.Width, m_Zeta.Memory.Height, ZetaKey | static_cast<std::uint32_t>(m_Zeta.Format) }) : nullptr;
        if (m_PassDepthEntry && m_Zeta.Format == ZetaFormat::Z24S8)
        {
            // The title uses as depth what it drew into the memory as colors.
            const auto drawn = m_Targets.find({ m_Zeta.Memory.Address, m_Zeta.Memory.Width, m_Zeta.Memory.Height, 0 });
            if (drawn != m_Targets.end() && drawn->second.Handle && drawn->second.Written > m_PassDepthEntry->Written && convertSurface(drawn->second.Handle, depth, { m_Zeta.Memory.Width, m_Zeta.Memory.Height }, true))
            {
                m_PassDepthEntry->Written = drawn->second.Written;
                m_PassDepthEntry->Stencil.reset();
                m_InterfaceStencil = false;
            }
        }
        // A pass covers what both its targets have.
        render::Extent size;
        if (color && depth && !interface)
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
        m_PassTargetSize = interface ? m_PassColorEntry->Size : scaled(size);
        m_Renderer.beginPass(color, depth, m_PassTargetSize, color && m_Color.Memory.Address == m_BackBuffer);
        if (stencil)
        {
            m_Renderer.clear({ .Depth = true, .Stencil = true, .StencilValue = *stencil, .Area = { 0, 0, m_PassTargetSize.Width, m_PassTargetSize.Height } });
            m_InterfaceStencil = true;
            m_InterfaceStencilAhead = false;
        }
    }

    bool GPU::interfaceStencil() const
    {
        if (m_Zeta.Format != ZetaFormat::Z24S8 || !hasMemory(m_Zeta.Memory))
        {
            return false;
        }
        const std::uint64_t packed = m_InterfaceSize.load(std::memory_order_relaxed);
        const render::Extent wanted{ static_cast<std::uint32_t>(packed >> 32), static_cast<std::uint32_t>(packed) };
        if (m_InterfaceStencil && m_InterfaceZetaFor == m_Zeta.Memory.Address && m_InterfaceZetaSize == wanted)
        {
            return true;
        }
        const auto zeta = m_Targets.find({ m_Zeta.Memory.Address, m_Zeta.Memory.Width, m_Zeta.Memory.Height, Z24S8Key });
        return zeta != m_Targets.end() && zeta->second.Stencil.has_value();
    }

    render::TargetHandle GPU::interfaceZeta(std::optional<std::uint8_t>& stencil)
    {
        stencil.reset();
        if (m_Zeta.Format != ZetaFormat::Z24S8 || !hasMemory(m_Zeta.Memory) || !m_PassColorEntry)
        {
            return {};
        }
        const render::Extent size = m_PassColorEntry->Size;
        const bool holds = m_InterfaceStencil && m_InterfaceZetaFor == m_Zeta.Memory.Address && m_InterfaceZetaSize == size && m_InterfaceZeta;
        if (!holds)
        {
            const auto zeta = m_Targets.find({ m_Zeta.Memory.Address, m_Zeta.Memory.Width, m_Zeta.Memory.Height, Z24S8Key });
            if (zeta == m_Targets.end() || !zeta->second.Stencil)
            {
                return {};
            }
            stencil = zeta->second.Stencil;
            m_InterfaceStencil = false;
            m_InterfaceZetaFor = m_Zeta.Memory.Address;
        }
        if (!m_InterfaceZeta || m_InterfaceZetaSize != size)
        {
            if (m_InterfaceZeta)
            {
                m_Renderer.destroyTarget(m_InterfaceZeta);
            }
            m_InterfaceZeta = m_Renderer.createTarget({ .Size = size, .PixelFormat = render::Format::Depth24Stencil8, .TitleAddress = m_Zeta.Memory.Address });
            m_InterfaceZetaSize = size;
            if (!m_InterfaceZeta)
            {
                logLine("nv2a: interface stencil {}x{} creation failed", size.Width, size.Height);
                m_InterfaceZetaSize = {};
                stencil.reset();
                return {};
            }
        }
        return m_InterfaceZeta;
    }

    void GPU::selectDensity(bool usesDepth, bool whole)
    {
        if (m_InterfaceFailed || (!m_Interface && m_StandingIn == 0) || m_BackBuffer == 0 || m_Color.Memory.Address != m_BackBuffer || m_Color.Format == ColorFormat::None ||
            !hasMemory(m_Color.Memory))
        {
            return;
        }
        // The open pass's is the current surface's.
        TargetEntry* open = m_Renderer.inPass() ? m_PassColorEntry : nullptr;
        if (!open)
        {
            if (!colorTarget(m_Color))
            {
                return;
            }
            open = &m_Targets.at({ m_Color.Memory.Address, m_Color.Memory.Width, m_Color.Memory.Height, 0 });
        }
        TargetEntry& entry = *open;
        const std::uint64_t packed = m_InterfaceSize.load(std::memory_order_relaxed);
        const render::Extent wanted{ static_cast<std::uint32_t>(packed >> 32), static_cast<std::uint32_t>(packed) };
        const render::Extent scene = entry.Interface ? entry.OtherSize : entry.Size;
        // As the scene's own target already is that large, the interface is drawn into it.
        const bool larger = wanted.Width > scene.Width || wanted.Height > scene.Height;
        const bool interface = m_Interface && !usesDepth && larger && wanted.Width != 0 && wanted.Height != 0;
        if (interface == entry.Interface && (!interface || entry.Size == wanted))
        {
            return;
        }
        m_Renderer.endPass();
        if (interface && entry.Interface)
        {
            // The interface's size changed while it stood in: back to the scene's first.
            if (!resample(entry.Handle, entry.Other, entry.OtherSize))
            {
                m_InterfaceFailed = true;
                return;
            }
            std::swap(entry.Handle, entry.Other);
            std::swap(entry.Size, entry.OtherSize);
            entry.Interface = false;
            m_StandingIn--;
        }
        if (interface && (!entry.Other || entry.OtherSize != wanted))
        {
            if (entry.Other)
            {
                m_Renderer.destroyTarget(entry.Other);
            }
            entry.Other = m_Renderer.createTarget({ .Size = wanted, .PixelFormat = renderFormat(m_Color.Format), .TitleAddress = m_Color.Memory.Address });
            entry.OtherSize = wanted;
            if (!entry.Other)
            {
                logLine("nv2a: interface target {}x{} creation failed", wanted.Width, wanted.Height);
                m_InterfaceFailed = true;
                return;
            }
        }
        if (!whole && !resample(entry.Handle, entry.Other, entry.OtherSize))
        {
            m_InterfaceFailed = true;
            return;
        }
        std::swap(entry.Handle, entry.Other);
        std::swap(entry.Size, entry.OtherSize);
        entry.Interface = interface;
        if (interface)
        {
            m_StandingIn++;
        }
        else
        {
            m_StandingIn--;
        }
    }

    bool GPU::resample(render::TargetHandle source, render::TargetHandle destination, render::Extent destinationSize)
    {
        if (!m_CopyShader)
        {
            if (!m_DisplayVertexShader)
            {
                m_DisplayVertexShader = m_Renderer.createShader(render::ShaderStage::Vertex, shader::nv2a::writeDisplayVertexShader());
            }
            m_CopyShader = m_Renderer.createShader(render::ShaderStage::Fragment, shader::nv2a::writeCopyFragmentShader());
            if (!m_DisplayVertexShader || !m_CopyShader)
            {
                // The interface is then drawn with the scene, at its size.
                logLine("nv2a: interface resampling unsupported");
                return false;
            }
        }
        render::DrawCall call;
        call.Pipeline.VertexShader = m_DisplayVertexShader;
        call.Pipeline.FragmentShader = m_CopyShader;
        call.Pipeline.ColorFormat = render::Format::BGRA8;
        call.State.Viewport = { 0, 0, destinationSize.Width, destinationSize.Height };
        call.State.Scissor = call.State.Viewport;
        call.Count = 3;
        // Stretched as presentation would have stretched it.
        render::TextureBinding& slot = call.Textures[shader::nv2a::DisplaySourceBinding - render::binding::FirstTexture];
        slot.Target = source;
        slot.Sampler = {
            .Minify = render::Filter::Linear,
            .Magnify = render::Filter::Linear,
            .U = render::AddressMode::ClampToEdge,
            .V = render::AddressMode::ClampToEdge,
            .W = render::AddressMode::ClampToEdge,
        };
        m_Renderer.beginPass(destination, {}, destinationSize, false);
        m_Renderer.draw(call);
        m_Renderer.endPass();
        return true;
    }

    void GPU::noteWrites(bool color, bool depth)
    {
        if (color && m_PassColorEntry)
        {
            m_PassColorEntry->Written = ++m_WriteOrder;
        }
        if (depth && m_PassDepthEntry)
        {
            m_PassDepthEntry->Written = ++m_WriteOrder;
        }
    }

    void GPU::clear(const ClearRequest& request)
    {
        const bool whole = request.Color && request.Area.X <= 0 && request.Area.Y <= 0 && request.Area.X + std::int64_t{ request.Area.Width } >= m_Color.Memory.Width &&
                           request.Area.Y + std::int64_t{ request.Area.Height } >= m_Color.Memory.Height;
        // While the interface stands in, depth and stencil are cleared in the surface's own
        // target, and the interface's colors where they are.
        const bool zeta = request.Depth || request.Stencil;
        const auto standing = m_BackBuffer != 0 && m_Color.Memory.Address == m_BackBuffer ? m_Targets.find({ m_Color.Memory.Address, m_Color.Memory.Width, m_Color.Memory.Height, 0 }) : m_Targets.end();
        if (zeta && standing != m_Targets.end() && standing->second.Interface)
        {
            clearZeta(request);
            if (!request.Color)
            {
                return;
            }
            ClearRequest color = request;
            color.Depth = false;
            color.Stencil = false;
            clear(color);
            return;
        }
        selectDensity(zeta, whole);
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
            .Area = scaledArea(request.Area),
        };
        // A8R8G8B8 to red, green, blue and alpha.
        for (int channel = 0; channel < 3; channel++)
        {
            values.ColorValue[channel] = static_cast<float>(request.ColorValue >> (16 - channel * 8) & 0xFF) / 255.0f;
        }
        values.ColorValue[3] = static_cast<float>(request.ColorValue >> 24) / 255.0f;
        m_Renderer.clear(values);
        noteWrites(values.Color, values.Depth || values.Stencil);
        if (values.Stencil && m_PassDepthEntry)
        {
            noteStencilClear(*m_PassDepthEntry, coversZeta(request.Area), request.StencilValue);
        }
    }

    bool GPU::coversZeta(const render::Rect& area) const noexcept
    {
        return area.X <= 0 && area.Y <= 0 && area.X + std::int64_t{ area.Width } >= m_Zeta.Memory.Width && area.Y + std::int64_t{ area.Height } >= m_Zeta.Memory.Height;
    }

    void GPU::noteStencilClear(TargetEntry& zeta, bool whole, std::uint8_t value)
    {
        zeta.Stencil = whole ? std::optional<std::uint8_t>(value) : std::nullopt;
        // The interface's takes the value again at its next pass.
        m_InterfaceStencil = false;
        m_InterfaceStencilAhead = false;
    }

    void GPU::clearZeta(const ClearRequest& request)
    {
        m_Renderer.endPass();
        const render::TargetHandle depth = zetaTarget(m_Zeta);
        if (!depth)
        {
            return;
        }
        m_PassGeneration++;
        m_PassColor = {};
        m_PassDepth = depth;
        m_PassColorEntry = nullptr;
        m_PassDepthEntry = &m_Targets.at({ m_Zeta.Memory.Address, m_Zeta.Memory.Width, m_Zeta.Memory.Height, ZetaKey | static_cast<std::uint32_t>(m_Zeta.Format) });
        m_PassSize = { m_Zeta.Memory.Width, m_Zeta.Memory.Height };
        m_PassTargetSize = scaled(m_PassSize);
        m_Renderer.beginPass({}, depth, m_PassTargetSize, false);
        m_Renderer.clear({
            .Depth = request.Depth,
            .Stencil = request.Stencil,
            .DepthValue = request.DepthValue,
            .StencilValue = request.StencilValue,
            .Area = scaledArea(request.Area),
        });
        noteWrites(false, true);
        if (request.Stencil)
        {
            noteStencilClear(*m_PassDepthEntry, coversZeta(request.Area), request.StencilValue);
        }
        // The next draw opens the interface's pass again.
        m_Renderer.endPass();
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
                logLine("nv2a: gamma ramp unsupported");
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
                logLine("nv2a: gamma ramp display target {}x{} creation failed", size.Width, size.Height);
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
        render::Extent size = scaled({ source.Memory.Width, source.Memory.Height });
        render::TargetHandle shown = colorTarget(source);
        if (shown)
        {
            size = m_Targets.at({ source.Memory.Address, source.Memory.Width, source.Memory.Height, 0 }).Size;
        }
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
        m_Vertices.sweep(m_Renderer.frameIndex());
        // Between frames, so that each is drawn at one scale.
        rescale();
    }

    std::uint32_t GPU::attachMaterial(TextureMaterial material)
    {
        if (!material.Writer || material.Size.Width == 0 || material.Size.Height == 0 || material.Levels == 0 || material.Levels > 16)
        {
            return 0;
        }
        std::size_t texels = 0;
        for (std::uint32_t level = 0; level < material.Levels; ++level)
        {
            texels += std::size_t{ std::max(material.Size.Width >> level, 1u) } * std::max(material.Size.Height >> level, 1u);
        }
        if (material.Texels.size() != texels)
        {
            return 0;
        }
        const std::uint32_t number = m_NextMaterial.fetch_add(1, std::memory_order_relaxed);
        const std::lock_guard lock(m_MaterialLock);
        m_MaterialChanges.push_back({ .Number = number, .Attach = std::move(material) });
        m_MaterialsChanged.store(true, std::memory_order_release);
        return number;
    }

    void GPU::detachMaterial(std::uint32_t material)
    {
        const std::lock_guard lock(m_MaterialLock);
        m_MaterialChanges.push_back({ .Number = material });
        m_MaterialsChanged.store(true, std::memory_order_release);
    }

    void GPU::setMaterialParameters(std::uint32_t material, MaterialParameters parameters)
    {
        const std::lock_guard lock(m_MaterialLock);
        m_MaterialChanges.push_back({ .Number = material, .Parameters = parameters });
        m_MaterialsChanged.store(true, std::memory_order_release);
    }

    void GPU::takeMaterials()
    {
        if (!m_MaterialsChanged.load(std::memory_order_acquire))
        {
            return;
        }
        std::vector<MaterialChange> changes;
        {
            const std::lock_guard lock(m_MaterialLock);
            changes.swap(m_MaterialChanges);
            m_MaterialsChanged.store(false, std::memory_order_relaxed);
        }
        const auto find = [this](std::uint32_t number)
        {
            return std::ranges::find_if(m_Materials, [number](const auto& entry)
            {
                return entry.second.Number == number;
            });
        };
        const auto drop = [this](auto it)
        {
            if (it->second.Texture)
            {
                m_Renderer.destroyTexture(it->second.Texture);
            }
            m_Materials.erase(it);
        };
        for (MaterialChange& change : changes)
        {
            if (change.Attach)
            {
                TextureMaterial& material = *change.Attach;
                const bjit::Address address = MemoryWatch::PhysicalWindow + (material.Texture & 0x7FFFFFFF);
                if (const auto it = m_Materials.find(address); it != m_Materials.end())
                {
                    drop(it);
                }
                const render::TextureHandle texture = m_Renderer.createTexture({ .Size = material.Size, .Levels = material.Levels, .TitleAddress = address });
                if (!texture)
                {
                    logLine("nv2a: material {} texture failed, {}x{}", change.Number, material.Size.Width, material.Size.Height);
                    continue;
                }
                std::span<const std::uint32_t> texels(material.Texels);
                for (std::uint32_t level = 0; level < material.Levels; ++level)
                {
                    const std::uint32_t width = std::max(material.Size.Width >> level, 1u);
                    const std::size_t count = std::size_t{ width } * std::max(material.Size.Height >> level, 1u);
                    m_Renderer.updateTexture(texture, level, 0, std::as_bytes(texels.first(count)), width * 4);
                    texels = texels.subspan(count);
                }
                m_MaterialWriters.emplace(change.Number, material.Writer);
                m_Materials[address] = { change.Number, texture, material.Levels, {} };
            }
            else if (const auto it = find(change.Number); it != m_Materials.end())
            {
                if (change.Parameters)
                {
                    it->second.Parameters = *change.Parameters;
                }
                else
                {
                    drop(it);
                }
            }
        }
    }
}
