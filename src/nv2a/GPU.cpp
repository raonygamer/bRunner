#include <runner/nv2a/GPU.hpp>

#include "MethodDecoder.hpp"
#include <runner/Log.hpp>
#include <runner/shader/nv2a/DisplayShaders.hpp>
#include <runner/shader/nv2a/SurfaceShaders.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace runner::nv2a
{
    namespace
    {
        /// Subchannel accepted for Kelvin methods.
        ///
        /// @note The XDK binds the 3D class to subchannel zero.
        constexpr std::uint32_t KelvinSubchannel = 0;

        /// Selects the host depth attachment format.
        ///
        /// @param format Zeta format selected by the title.
        /// @return Depth16 for Z16 or Depth24Stencil8 otherwise.
        render::Format RenderFormat(ZetaFormat format)
        {
            return format == ZetaFormat::Z16 ? render::Format::Depth16 : render::Format::Depth24Stencil8;
        }

        /// Checks whether a surface has storage and a nonempty extent.
        ///
        /// @param memory Title memory descriptor to inspect.
        /// @return True for a nonzero address, width and height.
        bool HasMemory(const SurfaceMemory& memory)
        {
            return memory.Address != 0 && memory.Width != 0 && memory.Height != 0;
        }

        /// Tag separating zeta formats from color views of the same memory in the target cache.
        constexpr std::uint32_t ZetaKey = 0x100;
        /// Tagged Z24S8 view used when matching color and depth aliases.
        constexpr std::uint32_t Z24S8Key = ZetaKey | static_cast<std::uint32_t>(ZetaFormat::Z24S8);
        /// Minimum surface scale when a render height is requested.
        constexpr float LeastScale = 0.1f;
        /// Maximum scale difference that can reuse existing render targets.
        constexpr float ScaleTolerance = 1e-4f;
    }

    render::Extent GPU::Scaled(render::Extent size) const noexcept
    {
        if (scaleX == 1.0f && scaleY == 1.0f)
        {
            return size;
        }
        return {
            std::max(1u, static_cast<std::uint32_t>(std::lround(static_cast<float>(size.Width) * scaleX))),
            std::max(1u, static_cast<std::uint32_t>(std::lround(static_cast<float>(size.Height) * scaleY))),
        };
    }

    render::Rect GPU::ScaledArea(const render::Rect& area) const noexcept
    {
        if (passTargetSize == passSize || passSize.Width == 0 || passSize.Height == 0)
        {
            return area;
        }
        // Each axis on its own: the interface's target need not keep the surface's aspect.
        const auto edge = [](std::int64_t position, std::uint32_t surface, std::uint32_t most)
        {
            const std::int64_t scaledPosition = std::llround(static_cast<double>(position) * most / surface);
            return static_cast<std::int32_t>(std::clamp<std::int64_t>(scaledPosition, 0, most));
        };
        const std::int32_t left = edge(area.X, passSize.Width, passTargetSize.Width);
        const std::int32_t top = edge(area.Y, passSize.Height, passTargetSize.Height);
        const std::int32_t right = edge(std::int64_t{ area.X } + area.Width, passSize.Width, passTargetSize.Width);
        const std::int32_t bottom = edge(std::int64_t{ area.Y } + area.Height, passSize.Height, passTargetSize.Height);
        return { left, top, static_cast<std::uint32_t>(right - left), static_cast<std::uint32_t>(bottom - top) };
    }

    void GPU::DropTargets()
    {
        // The renderer keeps each target until the frames that use it are done.
        for (const auto& [key, entry] : targets)
        {
            for (const render::TargetHandle handle : { entry.Handle, entry.Other })
            {
                if (handle)
                {
                    renderer.DestroyTarget(handle);
                }
            }
        }
        targets.clear();
        if (displayTarget)
        {
            renderer.DestroyTarget(displayTarget);
        }
        displayTarget = {};
        displaySize = {};
        lowestTargetAddress = std::numeric_limits<bjit::guest::Address>::max();
        highestTargetAddress = 0;
        if (interfaceZeta)
        {
            renderer.DestroyTarget(interfaceZeta);
        }
        interfaceZeta = {};
        interfaceZetaSize = {};
        interfaceZetaFor = 0;
        interfaceZetaCopied = 0;
        standingIn = 0;
        passColorEntry = nullptr;
        passDepthEntry = nullptr;
        passColor = {};
        passDepth = {};
    }

    void GPU::SetDeepColor(bool enabled) noexcept
    {
        deepColor.store(enabled, std::memory_order_relaxed);
    }

    void GPU::Rescale()
    {
        // Against the back buffer's height, which stays as the title presents surfaces of
        // other sizes, as its films do.
        auto height = renderHeight.load(std::memory_order_relaxed);
        const auto packed = interfaceSize.load(std::memory_order_relaxed);
        const render::Extent output{ static_cast<std::uint32_t>(packed >> 32), static_cast<std::uint32_t>(packed) };
        sceneSample = {};
        if (const auto sample = sceneSampling.load(std::memory_order_acquire))
        {
            sceneSample = sample(renderer.GetFrameIndex(), backBufferSize, height, output);
            if (sceneSample.Height)
                height = sceneSample.Height;
        }
        const auto raster = render::SceneSample::RasterSize(backBufferSize, height, output);
        const auto ratio = [](std::uint32_t pixels, std::uint32_t original)
        {
            return original ? std::max(static_cast<float>(pixels) / static_cast<float>(original), LeastScale) : 1.0f;
        };
        const float wantedX = ratio(raster.Width, backBufferSize.Width);
        const float wantedY = ratio(raster.Height, backBufferSize.Height);
        auto requested = requestedSamples.load(std::memory_order_relaxed);
        const auto& capabilities = renderer.GetCapabilities();
        const auto wantedFormat = deepColor.load(std::memory_order_relaxed) ? capabilities.TitleColor : render::Format::BGRA8;
        const auto supported = capabilities.SampleCounts;
        const auto validate = [supported](std::uint8_t count) -> std::uint8_t
        {
            return count && (count & (count - 1)) == 0 && (supported & count) ? count : 1;
        };
        requested.Scene = validate(requested.Scene);
        requested.Interface = validate(requested.Interface);
        if (std::fabs(wantedX - scaleX) <= ScaleTolerance && std::fabs(wantedY - scaleY) <= ScaleTolerance && requested.Scene == samples.Scene && requested.Interface == samples.Interface && wantedFormat == colorFormat)
        {
            return;
        }
        samples = requested;
        LogLine("nv2a: surface scale {:.3f} x {:.3f}, scene {}x, interface {}x, colour {}", wantedX, wantedY, samples.Scene, samples.Interface, wantedFormat == render::Format::RGBA16 ? "rgba16" : "bgra8");
        renderer.EndPass();
        DropTargets();
        colorFormat = wantedFormat;
        scaleX = wantedX;
        scaleY = wantedY;
    }

    std::size_t GPU::TargetKeyHash::operator()(const TargetKey& key) const noexcept
    {
        std::size_t hash = key.Address;
        hash = hash * 0x9E3779B97F4A7C15ull ^ (std::size_t(key.Width) << 32 | key.Height);
        return hash * 0x9E3779B97F4A7C15ull ^ key.Format;
    }

    GPU::GPU(render::Renderer& hostRenderer, const std::filesystem::path& cacheDirectory) :
        renderer(hostRenderer),
        colorFormat(hostRenderer.GetCapabilities().TitleColor),
        shaders(hostRenderer, cacheDirectory.empty() ? std::filesystem::path() : cacheDirectory / "nv2a-shader-keys.bin"),
        textures(hostRenderer, watch),
        vertices(hostRenderer, watch)
    {
        shaders.SetMaterials([this](std::uint32_t material) -> shader::nv2a::MaterialWriter
        {
            const auto it = materialWriters.find(material);
            return it == materialWriters.end() ? nullptr : it->second;
        });
    }

    GPU::~GPU()
    {
        renderer.EndPass();
        if (gammaTexture)
        {
            renderer.DestroyTexture(gammaTexture);
        }
        for (const auto& [address, material] : materials)
        {
            if (material.Texture)
            {
                renderer.DestroyTexture(material.Texture);
            }
        }
        for (const auto& [number, image] : nativeImages)
        {
            renderer.DestroyTexture(image.Texture);
        }
        for (const render::ShaderHandle shader : { displayVertexShader, gammaFragmentShader, depthToColorShader, colorToDepthShader, copyShader, depthCopyShader, nativeVertexShader, nativeFragmentShader })
        {
            if (shader)
            {
                renderer.DestroyShader(shader);
            }
        }
        DropTargets();
    }

    DecodeResult GPU::Execute(std::span<const std::uint32_t> words)
    {
        return packets::Decode(words, *this, [this](std::uint32_t subchannel, std::uint32_t method, std::span<const std::uint32_t> values)
        {
            return subchannel == KelvinSubchannel && kelvin.StoreRange(method, values);
        });
    }

    void GPU::Method(std::uint32_t subchannel, std::uint32_t method, std::uint32_t value)
    {
        if (subchannel != KelvinSubchannel)
        {
            if (!reportedSubchannel)
            {
                LogLine("nv2a: subchannel {} ignored, method {:#06x}", subchannel, method);
                reportedSubchannel = true;
            }
            return;
        }
        if (kelvin.Store(method, value) == Kelvin::Effect::Vertex)
        {
            AddImmediateVertex();
            return;
        }
        switch (method)
        {
        case kelvin::SetBeginEnd:
            if (value == 0)
            {
                EndPrimitive();
            }
            else
            {
                BeginPrimitive(static_cast<Primitive>(value));
            }
            break;
        case kelvin::DrawArrays:
            if (primitive != Primitive::None && (source == VertexSource::None || source == VertexSource::Arrays))
            {
                source = VertexSource::Arrays;
                const std::uint32_t first = value & 0xFFFFFF;
                const std::uint32_t count = (value >> 24) + 1;
                // Consecutive ranges join.
                if (!ranges.empty() && ranges.back().First + ranges.back().Count == first)
                {
                    ranges.back().Count += count;
                }
                else
                {
                    ranges.push_back({ first, count });
                }
            }
            break;
        case kelvin::ArrayElement16:
            if (primitive != Primitive::None && (source == VertexSource::None || source == VertexSource::Arrays))
            {
                source = VertexSource::Arrays;
                elements.push_back(value & 0xFFFF);
                elements.push_back(value >> 16);
                elementBounds.Add(value & 0xFFFF);
                elementBounds.Add(value >> 16);
            }
            break;
        case kelvin::ArrayElement32:
            if (primitive != Primitive::None && (source == VertexSource::None || source == VertexSource::Arrays))
            {
                source = VertexSource::Arrays;
                elements.push_back(value);
                elementBounds.Add(value);
            }
            break;
        case kelvin::InlineArray:
            if (primitive != Primitive::None && (source == VertexSource::None || source == VertexSource::Inline))
            {
                source = VertexSource::Inline;
                inlineWords.push_back(value);
            }
            break;
        case kelvin::ClearSurface:
            ClearFromMethods();
            break;
        default:
            break;
        }
    }

    render::TargetHandle GPU::Target(const TargetKey& key, render::Format format)
    {
        if (const auto it = targets.find(key); it != targets.end())
        {
            return it->second.Handle;
        }
        const render::TargetDescription description{
            .Size = Scaled({ key.Width, key.Height }),
            .PixelFormat = format,
            .TitleAddress = key.Address,
            .Samples = render::Extent{ key.Width, key.Height } == backBufferSize ? samples.Scene : std::uint8_t{ 1 },
        };
        const render::TargetHandle handle = renderer.CreateTarget(description);
        if (!handle)
        {
            LogLine("nv2a: render target creation failed, surface {:#010x} {}x{}", key.Address, key.Width, key.Height);
        }
        // Failures are kept too, so that they are not retried at every draw.
        targets.emplace(key, TargetEntry{ .Handle = handle, .Size = description.Size });
        lowestTargetAddress = std::min(lowestTargetAddress, key.Address);
        highestTargetAddress = std::max(highestTargetAddress, key.Address);
        return handle;
    }

    const GPU::TargetKey* GPU::SurfaceAt(bjit::guest::Address address, bool& depth)
    {
        depth = false;
        // Only an exact starting address can name a color or depth view.
        if (address < lowestTargetAddress || address > highestTargetAddress)
        {
            return nullptr;
        }
        const TargetKey* colorKey = nullptr;
        const TargetKey* zetaKey = nullptr;
        for (const auto& [key, entry] : targets)
        {
            if (key.Address != address || !entry.Handle)
            {
                continue;
            }
            if (key.Format < ZetaKey)
            {
                colorKey = &key;
            }
            else if (key.Format == Z24S8Key)
            {
                zetaKey = &key;
            }
        }
        if (!zetaKey)
        {
            return colorKey;
        }
        const TargetEntry& zetaEntry = targets.at(*zetaKey);
        if (zetaEntry.Written == 0 || (colorKey && targets.at(*colorKey).Written >= zetaEntry.Written))
        {
            return colorKey;
        }
        // The title reads depth it drew as colors: A8R8G8B8 is the color format whose texels
        // are Z24S8's size.
        const TargetKey key{ address, zetaKey->Width, zetaKey->Height, 0 };
        const render::TargetHandle handle = Target(key, colorFormat);
        if (!handle || !ConvertSurface(zetaEntry.Handle, handle, { key.Width, key.Height }, false))
        {
            return colorKey;
        }
        const auto converted = targets.find(key);
        converted->second.Written = zetaEntry.Written;
        depth = true;
        return &converted->first;
    }

    bool GPU::ConvertSurface(render::TargetHandle original, render::TargetHandle destination, render::Extent size, bool toDepth)
    {
        if (conversionFailed)
        {
            return false;
        }
        if (!depthToColorShader)
        {
            if (!displayVertexShader)
            {
                displayVertexShader = renderer.CreateShader(render::ShaderStage::Vertex, shader::nv2a::WriteDisplayVertexShader());
            }
            depthToColorShader = renderer.CreateShader(render::ShaderStage::Fragment, shader::nv2a::WriteDepthToColorShader());
            colorToDepthShader = renderer.CreateShader(render::ShaderStage::Fragment, shader::nv2a::WriteColorToDepthShader());
            if (!displayVertexShader || !depthToColorShader || !colorToDepthShader)
            {
                // Each view then keeps what was drawn into it alone.
                LogLine("nv2a: color/depth surface conversion unsupported");
                conversionFailed = true;
                return false;
            }
        }
        render::DrawCall call;
        call.Pipeline.VertexShader = displayVertexShader;
        call.Pipeline.FragmentShader = toDepth ? colorToDepthShader : depthToColorShader;
        if (toDepth)
        {
            call.Pipeline.DepthFormat = RenderFormat(ZetaFormat::Z24S8);
            // Every texel's depth replaced, whatever the target held.
            call.State.DepthTest = true;
            call.State.DepthWrite = true;
            call.State.DepthCompare = render::CompareOperation::Always;
        }
        else
        {
            call.Pipeline.ColorFormat = colorFormat;
        }
        const render::Extent target = Scaled(size);
        call.State.Viewport = { 0, 0, target.Width, target.Height };
        call.State.Scissor = call.State.Viewport;
        call.Count = 3;
        render::TextureBinding& slot = call.Textures[shader::nv2a::SurfaceSourceBinding - render::binding::FirstTexture];
        slot.Target = original;
        slot.Sampler = {
            .Minify = render::Filter::Nearest,
            .Magnify = render::Filter::Nearest,
            .U = render::AddressMode::ClampToEdge,
            .V = render::AddressMode::ClampToEdge,
            .W = render::AddressMode::ClampToEdge,
        };
        renderer.EndPass();
        renderer.BeginPass(toDepth ? render::TargetHandle{} : destination, toDepth ? destination : render::TargetHandle{}, target, false);
        renderer.Draw(call);
        renderer.EndPass();
        return true;
    }

    render::TargetHandle GPU::ColorTarget(const ColorSurface& surface)
    {
        if (surface.Format == ColorFormat::None || !HasMemory(surface.Memory))
        {
            return {};
        }
        // Color formats all render into the same format, so the surface's format does not
        // tell its targets apart: the title's color surface and the methods' view of it are
        // one target.
        const TargetKey key{ surface.Memory.Address, surface.Memory.Width, surface.Memory.Height, 0 };
        return Target(key, colorFormat);
    }

    render::Format GPU::GetPassDepthFormat() const noexcept
    {
        return passDepth ? RenderFormat(zeta.Format) : render::Format::Unknown;
    }

    render::TargetHandle GPU::ZetaTarget(const ZetaSurface& surface)
    {
        if (surface.Format == ZetaFormat::None || !HasMemory(surface.Memory))
        {
            return {};
        }
        // Zeta formats are kept apart from color ones at the same address.
        const TargetKey key{ surface.Memory.Address, surface.Memory.Width, surface.Memory.Height, 0x100u | static_cast<std::uint32_t>(surface.Format) };
        return Target(key, RenderFormat(surface.Format));
    }

    void GPU::SetSurfaces(const ColorSurface& colorSurface, const ZetaSurface& zetaSurface)
    {
        if (colorSurface == color && zetaSurface == zeta)
        {
            return;
        }
        renderer.EndPass();
        color = colorSurface;
        zeta = zetaSurface;
    }

    void GPU::BeginPass()
    {
        if (renderer.IsInPass())
        {
            return;
        }
        const render::TargetHandle colorHandle = ColorTarget(color);
        passColorEntry = colorHandle ? &targets.at({ color.Memory.Address, color.Memory.Width, color.Memory.Height, 0 }) : nullptr;
        // The interface's target is drawn with its own depth, made as it first needs it.
        const bool interfacePass = passColorEntry && passColorEntry->Interface;
        render::TargetHandle depth = {};
        if (!interfacePass)
        {
            depth = ZetaTarget(zeta);
        }
        else if (interfaceZetaWanted)
        {
            depth = InterfaceZeta();
        }
        passDepthEntry = depth && !interfacePass ? &targets.at({ zeta.Memory.Address, zeta.Memory.Width, zeta.Memory.Height, ZetaKey | static_cast<std::uint32_t>(zeta.Format) }) : nullptr;
        if (passDepthEntry && zeta.Format == ZetaFormat::Z24S8)
        {
            // The title uses as depth what it drew into the memory as colors.
            const auto drawn = targets.find({ zeta.Memory.Address, zeta.Memory.Width, zeta.Memory.Height, 0 });
            if (drawn != targets.end() && drawn->second.Handle && drawn->second.Written > passDepthEntry->Written && ConvertSurface(drawn->second.Handle, depth, { zeta.Memory.Width, zeta.Memory.Height }, true))
            {
                passDepthEntry->Written = drawn->second.Written;
            }
        }
        // A pass covers what both its targets have.
        render::Extent size;
        if (colorHandle && depth && !interfacePass)
        {
            size = { std::min(color.Memory.Width, zeta.Memory.Width), std::min(color.Memory.Height, zeta.Memory.Height) };
        }
        else if (colorHandle)
        {
            size = { color.Memory.Width, color.Memory.Height };
        }
        else if (depth)
        {
            size = { zeta.Memory.Width, zeta.Memory.Height };
        }
        else
        {
            return;
        }
        passColor = colorHandle;
        passDepth = depth;
        passSize = size;
        passTargetSize = interfacePass ? passColorEntry->Size : Scaled(size);
        const bool presented = colorHandle && color.Memory.Address == backBuffer;
        renderer.BeginPass(colorHandle, depth, passTargetSize, presented, {}, presented && !interface && depth ? sceneSample : render::SceneSample{});
    }

    bool GPU::HasInterfaceDepth() const
    {
        // Its depth is the surface's stretched, as the interface's colors are the back
        // buffer's.
        return !interfaceDepthFailed && zeta.Format != ZetaFormat::None && HasMemory(zeta.Memory) && zeta.Memory.Width == color.Memory.Width && zeta.Memory.Height == color.Memory.Height;
    }

    render::TargetHandle GPU::InterfaceZeta()
    {
        if (!passColorEntry || !HasInterfaceDepth())
        {
            return {};
        }
        const render::TargetHandle scene = ZetaTarget(zeta);
        if (!scene)
        {
            return {};
        }
        const TargetEntry& sceneEntry = targets.at({ zeta.Memory.Address, zeta.Memory.Width, zeta.Memory.Height, ZetaKey | static_cast<std::uint32_t>(zeta.Format) });
        const render::Extent size = passColorEntry->Size;
        if (!interfaceZeta || interfaceZetaSize != size)
        {
            if (interfaceZeta)
            {
                renderer.DestroyTarget(interfaceZeta);
            }
            interfaceZeta = renderer.CreateTarget({ .Size = size, .PixelFormat = RenderFormat(zeta.Format), .TitleAddress = zeta.Memory.Address, .Samples = samples.Interface });
            interfaceZetaSize = size;
            interfaceZetaFor = 0;
            if (!interfaceZeta)
            {
                LogLine("nv2a: interface depth {}x{} creation failed", size.Width, size.Height);
                interfaceZetaSize = {};
                interfaceDepthFailed = true;
                return {};
            }
        }
        if (interfaceZetaFor == zeta.Memory.Address && interfaceZetaCopied == sceneEntry.Written)
        {
            return interfaceZeta;
        }
        if (!depthCopyShader)
        {
            if (!displayVertexShader)
            {
                displayVertexShader = renderer.CreateShader(render::ShaderStage::Vertex, shader::nv2a::WriteDisplayVertexShader());
            }
            depthCopyShader = renderer.CreateShader(render::ShaderStage::Fragment, shader::nv2a::WriteDepthCopyShader());
            if (!displayVertexShader || !depthCopyShader)
            {
                // The interface then draws with depth at the scene's size.
                LogLine("nv2a: interface depth copy unsupported");
                interfaceDepthFailed = true;
                return {};
            }
        }
        render::DrawCall call;
        call.Pipeline.VertexShader = displayVertexShader;
        call.Pipeline.FragmentShader = depthCopyShader;
        call.Pipeline.DepthFormat = RenderFormat(zeta.Format);
        call.State.DepthTest = true;
        call.State.DepthWrite = true;
        call.State.DepthCompare = render::CompareOperation::Always;
        call.State.Viewport = { 0, 0, size.Width, size.Height };
        call.State.Scissor = call.State.Viewport;
        call.Count = 3;
        render::TextureBinding& slot = call.Textures[shader::nv2a::SurfaceSourceBinding - render::binding::FirstTexture];
        slot.Target = scene;
        slot.Sampler = {
            .Minify = render::Filter::Nearest,
            .Magnify = render::Filter::Nearest,
            .U = render::AddressMode::ClampToEdge,
            .V = render::AddressMode::ClampToEdge,
            .W = render::AddressMode::ClampToEdge,
        };
        renderer.BeginPass({}, interfaceZeta, size, false);
        renderer.Draw(call);
        renderer.EndPass();
        interfaceZetaFor = zeta.Memory.Address;
        interfaceZetaCopied = sceneEntry.Written;
        return interfaceZeta;
    }

    void GPU::SelectDensity(bool usesZeta, bool whole)
    {
        if (interfaceFailed || (!interface && standingIn == 0) || backBuffer == 0 || color.Memory.Address != backBuffer || color.Format == ColorFormat::None ||
            !HasMemory(color.Memory))
        {
            return;
        }
        // The open pass's is the current surface's.
        TargetEntry* open = renderer.IsInPass() ? passColorEntry : nullptr;
        if (!open)
        {
            if (!ColorTarget(color))
            {
                return;
            }
            open = &targets.at({ color.Memory.Address, color.Memory.Width, color.Memory.Height, 0 });
        }
        TargetEntry& entry = *open;
        render::SceneInfo resolve{};
        if (interface && !entry.Interface && !whole && !usesZeta && entry.Written)
            resolve = renderer.BeforeInterface(entry.Handle, entry.Size, sceneSample);
        const std::uint64_t packed = interfaceSize.load(std::memory_order_relaxed);
        render::Extent wanted{ static_cast<std::uint32_t>(packed >> 32), static_cast<std::uint32_t>(packed) };
        const render::Extent scene = entry.Interface ? entry.OtherSize : entry.Size;
        // Different raster densities require separate targets even at the same resolution.
        const bool larger = wanted.Width > scene.Width || wanted.Height > scene.Height;
        if (!larger || !wanted.Width || !wanted.Height)
            wanted = scene;
        const bool drawsInterface = interface && !usesZeta && (wanted != scene || samples.Interface != samples.Scene || sceneSample.Resolve);
        if (drawsInterface == entry.Interface && (!drawsInterface || entry.Size == wanted))
        {
            return;
        }
        renderer.EndPass();
        if (drawsInterface && entry.Interface)
        {
            // The interface's size changed while it stood in: back to the scene's first.
            if (!Resample(entry.Handle, entry.Other, entry.OtherSize))
            {
                interfaceFailed = true;
                return;
            }
            std::swap(entry.Handle, entry.Other);
            std::swap(entry.Size, entry.OtherSize);
            entry.Interface = false;
            standingIn--;
        }
        if (drawsInterface && (!entry.Other || entry.OtherSize != wanted))
        {
            if (entry.Other)
            {
                renderer.DestroyTarget(entry.Other);
            }
            entry.Other = renderer.CreateTarget({ .Size = wanted, .PixelFormat = colorFormat, .TitleAddress = color.Memory.Address, .Samples = samples.Interface });
            entry.OtherSize = wanted;
            if (!entry.Other)
            {
                LogLine("nv2a: interface target {}x{} creation failed", wanted.Width, wanted.Height);
                interfaceFailed = true;
                return;
            }
        }
        if (!whole && !Resample(entry.Handle, entry.Other, entry.OtherSize, resolve))
        {
            interfaceFailed = true;
            return;
        }
        std::swap(entry.Handle, entry.Other);
        std::swap(entry.Size, entry.OtherSize);
        entry.Interface = drawsInterface;
        if (drawsInterface)
        {
            standingIn++;
        }
        else
        {
            standingIn--;
        }
    }

    bool GPU::Resample(render::TargetHandle original, render::TargetHandle destination, render::Extent destinationSize, render::SceneInfo resolve)
    {
        if (!copyShader)
        {
            if (!displayVertexShader)
            {
                displayVertexShader = renderer.CreateShader(render::ShaderStage::Vertex, shader::nv2a::WriteDisplayVertexShader());
            }
            copyShader = renderer.CreateShader(render::ShaderStage::Fragment, shader::nv2a::WriteCopyFragmentShader());
            if (!displayVertexShader || !copyShader)
            {
                // The interface is then drawn with the scene, at its size.
                LogLine("nv2a: interface resampling unsupported");
                return false;
            }
        }
        render::DrawCall call;
        call.Pipeline.VertexShader = displayVertexShader;
        call.Pipeline.FragmentShader = copyShader;
        call.Pipeline.ColorFormat = colorFormat;
        call.State.Viewport = { 0, 0, destinationSize.Width, destinationSize.Height };
        call.State.Scissor = call.State.Viewport;
        call.Count = 3;
        // Stretched as presentation would have stretched it.
        render::TextureBinding& slot = call.Textures[shader::nv2a::DisplaySourceBinding - render::binding::FirstTexture];
        slot.Target = original;
        slot.Sampler = {
            .Minify = render::Filter::Linear,
            .Magnify = render::Filter::Linear,
            .U = render::AddressMode::ClampToEdge,
            .V = render::AddressMode::ClampToEdge,
            .W = render::AddressMode::ClampToEdge,
        };
        renderer.BeginPass(destination, {}, destinationSize, false, resolve);
        renderer.Draw(call);
        renderer.EndPass();
        return true;
    }

    void GPU::NoteWrites(bool colorWritten, bool depth)
    {
        if (colorWritten && passColorEntry)
        {
            passColorEntry->Written = ++writeOrder;
        }
        if (depth && passDepthEntry)
        {
            passDepthEntry->Written = ++writeOrder;
        }
    }

    void GPU::Clear(const ClearRequest& request)
    {
        const bool whole = request.Color && request.Area.X <= 0 && request.Area.Y <= 0 && request.Area.X + std::int64_t{ request.Area.Width } >= color.Memory.Width &&
                           request.Area.Y + std::int64_t{ request.Area.Height } >= color.Memory.Height;
        SelectDensity(request.Depth || request.Stencil, whole);
        BeginPass();
        if (!renderer.IsInPass())
        {
            return;
        }
        render::ClearValues values{
            .Color = request.Color,
            .Depth = request.Depth,
            .Stencil = request.Stencil,
            .DepthValue = request.DepthValue,
            .StencilValue = request.StencilValue,
            .Area = ScaledArea(request.Area),
        };
        // A8R8G8B8 to red, green, blue and alpha.
        for (int channel = 0; channel < 3; channel++)
        {
            values.ColorValue[channel] = static_cast<float>(request.ColorValue >> (16 - channel * 8) & 0xFF) / 255.0f;
        }
        values.ColorValue[3] = static_cast<float>(request.ColorValue >> 24) / 255.0f;
        renderer.Clear(values);
        NoteWrites(values.Color, values.Depth || values.Stencil);
    }

    void GPU::ClearFromMethods()
    {
        using namespace kelvin;
        const std::uint32_t flags = kelvin.Value(ClearSurface);
        const std::uint32_t zetaClearValue = kelvin.Value(SetZStencilClearValue);
        const std::uint32_t horizontal = kelvin.Value(SetClearRectHorizontal);
        const std::uint32_t vertical = kelvin.Value(SetClearRectVertical);
        const bool wide = zeta.Format != ZetaFormat::Z16;
        const std::uint32_t left = horizontal & 0xFFFF;
        const std::uint32_t top = vertical & 0xFFFF;
        const std::uint32_t right = horizontal >> 16;
        const std::uint32_t bottom = vertical >> 16;
        Clear({
            .Color = (flags & 0xF0) != 0,
            .Depth = (flags & 0x1) != 0,
            .Stencil = (flags & 0x2) != 0 && wide,
            .ColorValue = kelvin.Value(SetColorClearValue),
            .DepthValue = wide ? static_cast<float>(zetaClearValue >> 8) / 16777215.0f : static_cast<float>(zetaClearValue & 0xFFFF) / 65535.0f,
            .StencilValue = static_cast<std::uint8_t>(zetaClearValue & 0xFF),
            // The maximum is inclusive.
            .Area = { static_cast<std::int32_t>(left), static_cast<std::int32_t>(top), right >= left ? right - left + 1 : 0, bottom >= top ? bottom - top + 1 : 0 },
        });
    }

    void GPU::SetGammaRamp(std::span<const std::uint8_t, GammaEntries> red, std::span<const std::uint8_t, GammaEntries> green, std::span<const std::uint8_t, GammaEntries> blue)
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
        if (texels == gammaTexels && identity == gammaIdentity)
        {
            return;
        }
        gammaTexels = texels;
        gammaIdentity = identity;
        gammaChanged = true;
    }

    render::TargetHandle GPU::ApplyGamma(render::TargetHandle original, render::Extent size)
    {
        if (gammaFailed)
        {
            return {};
        }
        if (!gammaTexture)
        {
            displayVertexShader = renderer.CreateShader(render::ShaderStage::Vertex, shader::nv2a::WriteDisplayVertexShader());
            gammaFragmentShader = renderer.CreateShader(render::ShaderStage::Fragment, shader::nv2a::WriteGammaFragmentShader());
            gammaTexture = renderer.CreateTexture({ .Size = { GammaEntries, 1 } });
            if (!displayVertexShader || !gammaFragmentShader || !gammaTexture)
            {
                // The frame is still shown, without its ramp.
                LogLine("nv2a: gamma ramp unsupported");
                gammaFailed = true;
                return {};
            }
            gammaChanged = true;
        }
        if (gammaChanged)
        {
            renderer.UpdateTexture(gammaTexture, 0, 0, std::as_bytes(std::span(gammaTexels)), GammaEntries * 4);
            gammaChanged = false;
        }
        if (!displayTarget || displaySize != size)
        {
            if (displayTarget)
            {
                renderer.DestroyTarget(displayTarget);
            }
            displaySize = size;
            displayTarget = renderer.CreateTarget({ .Size = size, .PixelFormat = colorFormat });
            if (!displayTarget)
            {
                LogLine("nv2a: gamma ramp display target {}x{} creation failed", size.Width, size.Height);
                gammaFailed = true;
                return {};
            }
        }

        render::DrawCall call;
        call.Pipeline.VertexShader = displayVertexShader;
        call.Pipeline.FragmentShader = gammaFragmentShader;
        call.Pipeline.ColorFormat = colorFormat;
        call.State.Viewport = { 0, 0, size.Width, size.Height };
        call.State.Scissor = call.State.Viewport;
        call.Count = 3;
        // The source is shown pixel for pixel. Each eight-bit value reads its own ramp entry,
        // and a deeper surface's values between two entries blend them.
        const render::SamplerDescription exact{
            .Minify = render::Filter::Nearest,
            .Magnify = render::Filter::Nearest,
            .U = render::AddressMode::ClampToEdge,
            .V = render::AddressMode::ClampToEdge,
            .W = render::AddressMode::ClampToEdge,
        };
        render::SamplerDescription between = exact;
        between.Minify = between.Magnify = render::Filter::Linear;
        render::TextureBinding& shownSlot = call.Textures[shader::nv2a::DisplaySourceBinding - render::binding::FirstTexture];
        shownSlot.Target = original;
        shownSlot.Sampler = exact;
        render::TextureBinding& rampSlot = call.Textures[shader::nv2a::DisplayRampBinding - render::binding::FirstTexture];
        rampSlot.Texture = gammaTexture;
        rampSlot.Sampler = between;
        renderer.BeginPass(displayTarget, {}, size, false);
        renderer.Draw(call);
        renderer.EndPass();
        return displayTarget;
    }

    void GPU::Present(const ColorSurface& surface)
    {
        interfaceZetaWanted = false;
        render::Extent size = Scaled({ surface.Memory.Width, surface.Memory.Height });
        render::TargetHandle shown = ColorTarget(surface);
        if (shown)
        {
            size = targets.at({ surface.Memory.Address, surface.Memory.Width, surface.Memory.Height, 0 }).Size;
        }
        render::TextureHandle ramp;
        if (shown && !gammaIdentity)
        {
            renderer.EndPass();
            if (const render::TargetHandle corrected = ApplyGamma(shown, size))
            {
                shown = corrected;
                ramp = gammaTexture;
            }
        }
        renderer.Present(shown, size, colorFormat, !std::exchange(repeatFrame, false), ramp);
        textures.Sweep(renderer.GetFrameIndex());
        vertices.Sweep(renderer.GetFrameIndex());
        // Between frames, so that each is drawn at one scale.
        Rescale();
    }

    TextureCache& GPU::GetTextureCache() noexcept
    {
        return textures;
    }

    std::uint32_t GPU::AttachMaterial(TextureMaterial material)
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
        const std::uint32_t number = nextMaterial.fetch_add(1, std::memory_order_relaxed);
        const std::lock_guard lock(materialLock);
        materialChanges.push_back({ .Number = number, .Attach = std::move(material) });
        materialsChanged.store(true, std::memory_order_release);
        return number;
    }

    void GPU::DetachMaterial(std::uint32_t material)
    {
        const std::lock_guard lock(materialLock);
        materialChanges.push_back({ .Number = material });
        materialsChanged.store(true, std::memory_order_release);
    }

    void GPU::SetMaterialParameters(std::uint32_t material, MaterialParameters parameters)
    {
        const std::lock_guard lock(materialLock);
        materialChanges.push_back({ .Number = material, .Parameters = parameters });
        materialsChanged.store(true, std::memory_order_release);
    }

    void GPU::TakeMaterials()
    {
        if (!materialsChanged.load(std::memory_order_acquire))
        {
            return;
        }
        std::vector<MaterialChange> changes;
        {
            const std::lock_guard lock(materialLock);
            changes.swap(materialChanges);
            materialsChanged.store(false, std::memory_order_relaxed);
        }
        const auto find = [this](std::uint32_t number)
        {
            return std::ranges::find_if(materials, [number](const auto& entry)
            {
                return entry.second.Number == number;
            });
        };
        const auto drop = [this](auto it)
        {
            if (it->second.Texture)
            {
                renderer.DestroyTexture(it->second.Texture);
            }
            materials.erase(it);
        };
        for (MaterialChange& change : changes)
        {
            if (change.Attach)
            {
                TextureMaterial& material = *change.Attach;
                const bjit::guest::Address address = MemoryWatch::PhysicalWindow + (material.Texture & 0x7FFFFFFF);
                if (const auto it = materials.find(address); it != materials.end())
                {
                    drop(it);
                }
                const render::TextureHandle texture = renderer.CreateTexture({ .Size = material.Size, .Levels = material.Levels, .TitleAddress = address });
                if (!texture)
                {
                    LogLine("nv2a: material {} texture failed, {}x{}", change.Number, material.Size.Width, material.Size.Height);
                    continue;
                }
                std::span<const std::uint32_t> texels(material.Texels);
                for (std::uint32_t level = 0; level < material.Levels; ++level)
                {
                    const std::uint32_t width = std::max(material.Size.Width >> level, 1u);
                    const std::size_t count = std::size_t{ width } * std::max(material.Size.Height >> level, 1u);
                    renderer.UpdateTexture(texture, level, 0, std::as_bytes(texels.first(count)), width * 4);
                    texels = texels.subspan(count);
                }
                materialWriters.emplace(change.Number, material.Writer);
                materials[address] = { change.Number, texture, material.Levels, {} };
            }
            else if (const auto it = find(change.Number); it != materials.end())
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
