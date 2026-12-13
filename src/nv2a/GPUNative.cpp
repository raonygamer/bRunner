#include <runner/nv2a/GPU.hpp>

#include "Log.hpp"
#include <runner/shader/nv2a/NativeShaders.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace runner::nv2a
{
    void GPU::CreateNativeImage(std::uint32_t image, render::Extent size)
    {
        const render::TextureHandle texture = renderer.CreateTexture({ .Size = size });
        if (!texture)
        {
            LogLine("nv2a: native image {} ({}x{}) creation failed", image, size.Width, size.Height);
            return;
        }
        nativeImages[image] = { texture, size };
    }

    void GPU::UpdateNativeImage(std::uint32_t image, std::span<const std::byte> texels, std::uint32_t rowPitch)
    {
        const auto found = nativeImages.find(image);
        if (found == nativeImages.end() || texels.size() < std::size_t{ rowPitch } * found->second.Size.Height)
        {
            return;
        }
        renderer.UpdateTexture(found->second.Texture, 0, 0, texels, rowPitch);
    }

    void GPU::DestroyNativeImage(std::uint32_t image)
    {
        const auto found = nativeImages.find(image);
        if (found == nativeImages.end())
        {
            return;
        }
        // The renderer keeps it until the frames that use it are done.
        renderer.DestroyTexture(found->second.Texture);
        nativeImages.erase(found);
    }

    void GPU::DrawNative(std::uint32_t image, std::span<const NativeVertex> triangles, NativeClip clip)
    {
        const auto found = nativeImages.find(image);
        if (nativeFailed || triangles.size() < 3 || found == nativeImages.end())
        {
            return;
        }
        if (!nativeVertexShader)
        {
            nativeVertexShader = renderer.CreateShader(render::ShaderStage::Vertex, shader::nv2a::WriteNativeVertexShader());
            nativeFragmentShader = renderer.CreateShader(render::ShaderStage::Fragment, shader::nv2a::WriteNativeFragmentShader());
            if (!nativeVertexShader || !nativeFragmentShader)
            {
                // The title still runs; what the runtime draws natively does not show.
                LogLine("nv2a: native drawing unsupported");
                nativeFailed = true;
                return;
            }
        }
        // As the title's 2D drawing: without depth or stencil, so at the interface's
        // resolution while it draws its interface.
        SelectDensity(false, false);
        BeginPass();
        if (!renderer.IsInPass() || !passColor || passSize.Width == 0 || passSize.Height == 0)
        {
            return;
        }
        // Cut to what the pass's targets have, in their pixels.
        const float across = static_cast<float>(passTargetSize.Width) / static_cast<float>(passSize.Width);
        const float down = static_cast<float>(passTargetSize.Height) / static_cast<float>(passSize.Height);
        const auto edge = [](float position, float factor, std::uint32_t most)
        {
            return static_cast<std::int32_t>(std::clamp(std::round(position * factor), 0.f, static_cast<float>(most)));
        };
        const std::int32_t left = edge(clip.Left, across, passTargetSize.Width);
        const std::int32_t top = edge(clip.Top, down, passTargetSize.Height);
        const std::int32_t right = edge(clip.Right, across, passTargetSize.Width);
        const std::int32_t bottom = edge(clip.Bottom, down, passTargetSize.Height);
        if (right <= left || bottom <= top)
        {
            return;
        }

        render::DrawCall call;
        render::PipelineDescription& pipeline = call.Pipeline;
        pipeline.VertexShader = nativeVertexShader;
        pipeline.FragmentShader = nativeFragmentShader;
        pipeline.PrimitiveTopology = render::Topology::Triangles;
        pipeline.AttributeCount = 3;
        pipeline.BindingCount = 1;
        pipeline.Attributes[0] = { .Location = 0, .Binding = 0, .Format = { render::VertexComponent::Float32, 2 }, .Offset = offsetof(NativeVertex, X) };
        pipeline.Attributes[1] = { .Location = 1, .Binding = 0, .Format = { render::VertexComponent::Float32, 2 }, .Offset = offsetof(NativeVertex, U) };
        pipeline.Attributes[2] = { .Location = 2, .Binding = 0, .Format = { render::VertexComponent::UNorm8, 4 }, .Offset = offsetof(NativeVertex, Colour) };
        pipeline.Bindings[0] = { .Stride = sizeof(NativeVertex) };
        pipeline.Blend = {
            .Enable = true,
            .SourceColor = render::BlendFactor::SourceAlpha,
            .DestinationColor = render::BlendFactor::InverseSourceAlpha,
            .SourceAlpha = render::BlendFactor::One,
            .DestinationAlpha = render::BlendFactor::InverseSourceAlpha,
        };
        // The pass's formats, as the title's draws give them.
        pipeline.ColorFormat = render::Format::BGRA8;
        pipeline.DepthFormat = GetPassDepthFormat();
        call.State.Viewport = { 0, 0, passTargetSize.Width, passTargetSize.Height };
        call.State.Scissor = { left, top, static_cast<std::uint32_t>(right - left), static_cast<std::uint32_t>(bottom - top) };
        const std::size_t count = triangles.size() - triangles.size() % 3;
        call.Vertices[0] = std::as_bytes(triangles.first(count));
        call.Count = static_cast<std::uint32_t>(count);
        // The surface's pixels to clip space.
        const std::array<float, 4> mapping = { 2.f / static_cast<float>(passSize.Width), 2.f / static_cast<float>(passSize.Height), -1.f, -1.f };
        call.VertexUniforms = { std::as_bytes(std::span(mapping)), 0 };
        render::TextureBinding& slot = call.Textures[shader::nv2a::NativeImageBinding - render::binding::FirstTexture];
        slot.Texture = found->second.Texture;
        slot.Sampler = {
            .Minify = render::Filter::Linear,
            .Magnify = render::Filter::Linear,
            .U = render::AddressMode::ClampToEdge,
            .V = render::AddressMode::ClampToEdge,
            .W = render::AddressMode::ClampToEdge,
        };
        renderer.Draw(call);
        NoteWrites(true, false);
    }
}
