#include <runner/nv2a/GPU.hpp>

#include "Log.hpp"
#include <runner/shader/nv2a/NativeShaders.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace runner::nv2a
{
    void GPU::createNativeImage(std::uint32_t image, render::Extent size)
    {
        const render::TextureHandle texture = m_Renderer.createTexture({ .Size = size });
        if (!texture)
        {
            logLine("nv2a: native image {} ({}x{}) creation failed", image, size.Width, size.Height);
            return;
        }
        m_NativeImages[image] = { texture, size };
    }

    void GPU::updateNativeImage(std::uint32_t image, std::span<const std::byte> texels, std::uint32_t rowPitch)
    {
        const auto found = m_NativeImages.find(image);
        if (found == m_NativeImages.end() || texels.size() < std::size_t{ rowPitch } * found->second.Size.Height)
        {
            return;
        }
        m_Renderer.updateTexture(found->second.Texture, 0, 0, texels, rowPitch);
    }

    void GPU::destroyNativeImage(std::uint32_t image)
    {
        const auto found = m_NativeImages.find(image);
        if (found == m_NativeImages.end())
        {
            return;
        }
        // The renderer keeps it until the frames that use it are done.
        m_Renderer.destroyTexture(found->second.Texture);
        m_NativeImages.erase(found);
    }

    void GPU::drawNative(std::uint32_t image, std::span<const NativeVertex> vertices, NativeClip clip)
    {
        const auto found = m_NativeImages.find(image);
        if (m_NativeFailed || vertices.size() < 3 || found == m_NativeImages.end())
        {
            return;
        }
        if (!m_NativeVertexShader)
        {
            m_NativeVertexShader = m_Renderer.createShader(render::ShaderStage::Vertex, shader::nv2a::writeNativeVertexShader());
            m_NativeFragmentShader = m_Renderer.createShader(render::ShaderStage::Fragment, shader::nv2a::writeNativeFragmentShader());
            if (!m_NativeVertexShader || !m_NativeFragmentShader)
            {
                // The title still runs; what the runtime draws natively does not show.
                logLine("nv2a: native drawing unsupported");
                m_NativeFailed = true;
                return;
            }
        }
        // As the title's 2D drawing: without depth or stencil, so at the interface's
        // resolution while it draws its interface.
        selectDensity(false, false);
        beginPass();
        if (!m_Renderer.inPass() || !m_PassColor || m_PassSize.Width == 0 || m_PassSize.Height == 0)
        {
            return;
        }
        // Cut to what the pass's targets have, in their pixels.
        const float across = static_cast<float>(m_PassTargetSize.Width) / static_cast<float>(m_PassSize.Width);
        const float down = static_cast<float>(m_PassTargetSize.Height) / static_cast<float>(m_PassSize.Height);
        const auto edge = [](float position, float scale, std::uint32_t most)
        {
            return static_cast<std::int32_t>(std::clamp(std::round(position * scale), 0.f, static_cast<float>(most)));
        };
        const std::int32_t left = edge(clip.Left, across, m_PassTargetSize.Width);
        const std::int32_t top = edge(clip.Top, down, m_PassTargetSize.Height);
        const std::int32_t right = edge(clip.Right, across, m_PassTargetSize.Width);
        const std::int32_t bottom = edge(clip.Bottom, down, m_PassTargetSize.Height);
        if (right <= left || bottom <= top)
        {
            return;
        }

        render::DrawCall call;
        render::PipelineDescription& pipeline = call.Pipeline;
        pipeline.VertexShader = m_NativeVertexShader;
        pipeline.FragmentShader = m_NativeFragmentShader;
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
        pipeline.DepthFormat = m_PassDepth ? (m_Zeta.Format == ZetaFormat::Z16 ? render::Format::Depth16 : render::Format::Depth24Stencil8) : render::Format::Unknown;
        call.State.Viewport = { 0, 0, m_PassTargetSize.Width, m_PassTargetSize.Height };
        call.State.Scissor = { left, top, static_cast<std::uint32_t>(right - left), static_cast<std::uint32_t>(bottom - top) };
        const std::size_t count = vertices.size() - vertices.size() % 3;
        call.Vertices[0] = std::as_bytes(vertices.first(count));
        call.Count = static_cast<std::uint32_t>(count);
        // The surface's pixels to clip space.
        const std::array<float, 4> mapping = { 2.f / static_cast<float>(m_PassSize.Width), 2.f / static_cast<float>(m_PassSize.Height), -1.f, -1.f };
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
        m_Renderer.draw(call);
        noteWrites(true, false);
    }
}
