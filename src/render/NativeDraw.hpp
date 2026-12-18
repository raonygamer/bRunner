#pragma once

#include <runner/render/DrawTypes.hpp>
#include <runner/render/NativeVertex.hpp>

namespace runner::render
{
    /// Sets up a textured, alpha blended draw in native surface coordinates.
    ///
    /// @param call Fresh draw description.
    /// @param mapping Storage borrowed through submission for the clip transform.
    /// @param vertex Native vertex shader.
    /// @param fragment Native fragment shader sampling the first image slot.
    /// @param color Format of the pass's colour attachment.
    /// @param depth Format of the pass's depth attachment.
    /// @param target Output extent in pixels.
    /// @param surface Logical coordinate extent in pixels.
    /// @param clip Scissor in output pixels.
    /// @param triangles Vertices borrowed through submission.
    /// @param texture Image sampled by each triangle.
    inline void PrepareNativeDraw(DrawCall& call, std::array<float, 4>& mapping, ShaderHandle vertex, ShaderHandle fragment, Format color, Format depth, Extent target, Extent surface, Rect clip, std::span<const NativeVertex> triangles, TextureHandle texture)
    {

        PipelineDescription& pipeline = call.Pipeline;
        pipeline.VertexShader = vertex;
        pipeline.FragmentShader = fragment;
        pipeline.PrimitiveTopology = Topology::Triangles;
        pipeline.AttributeCount = 4;
        pipeline.BindingCount = 1;
        pipeline.Attributes[0] = { .Location = 0, .Binding = 0, .Format = { VertexComponent::Float32, 2 }, .Offset = offsetof(NativeVertex, X) };
        pipeline.Attributes[1] = { .Location = 1, .Binding = 0, .Format = { VertexComponent::Float32, 2 }, .Offset = offsetof(NativeVertex, U) };
        pipeline.Attributes[2] = { .Location = 2, .Binding = 0, .Format = { VertexComponent::UNorm8, 4 }, .Offset = offsetof(NativeVertex, Colour) };
        pipeline.Attributes[3] = { .Location = 3, .Binding = 0, .Format = { VertexComponent::Float32, 1 }, .Offset = offsetof(NativeVertex, Depth) };
        pipeline.Bindings[0] = { .Stride = sizeof(NativeVertex) };
        pipeline.Blend = {
            .Enable = true,
            .SourceColor = BlendFactor::SourceAlpha,
            .DestinationColor = BlendFactor::InverseSourceAlpha,
            .SourceAlpha = BlendFactor::One,
            .DestinationAlpha = BlendFactor::InverseSourceAlpha,
        };
        pipeline.ColorFormat = color;
        pipeline.DepthFormat = depth;
        call.State.Viewport = { 0, 0, target.Width, target.Height };
        call.State.Scissor = clip;
        const std::size_t count = triangles.size() - triangles.size() % 3;
        call.Vertices[0] = std::as_bytes(triangles.first(count));
        call.Count = static_cast<std::uint32_t>(count);
        // The surface's pixels to clip space.
        mapping = { 2.f / static_cast<float>(surface.Width), 2.f / static_cast<float>(surface.Height), -1.f, -1.f };
        call.VertexUniforms = { std::as_bytes(std::span(mapping)), 0 };
        TextureBinding& slot = call.Textures[0];
        slot.Texture = texture;
        slot.Sampler = {
            .Minify = Filter::Linear,
            .Magnify = Filter::Linear,
            .U = AddressMode::ClampToEdge,
            .V = AddressMode::ClampToEdge,
            .W = AddressMode::ClampToEdge,
        };
    }
}
