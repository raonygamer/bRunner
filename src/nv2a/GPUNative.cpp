#include <runner/nv2a/GPU.hpp>

#include "render/NativeDraw.hpp"
#include <runner/Log.hpp>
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

    void GPU::DrawNative(std::uint32_t image, std::span<const NativeVertex> triangles, NativeClip clip, NativeDepth depthMode)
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
        // Keep depth-tested draws on the surface paired with the scene's depth buffer.
        SelectDensity(depthMode != NativeDepth::Overlay, false);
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

        static_assert(shader::nv2a::NativeImageBinding == render::binding::FirstTexture);
        render::DrawCall call;
        std::array<float, 4> mapping;
        render::PrepareNativeDraw(call, mapping, nativeVertexShader, nativeFragmentShader, colorFormat, GetPassDepthFormat(), passTargetSize, passSize, { left, top, static_cast<std::uint32_t>(right - left), static_cast<std::uint32_t>(bottom - top) }, triangles, found->second.Texture);
        call.State.DepthTest = depthMode != NativeDepth::Overlay && passDepth;
        call.State.DepthWrite = depthMode == NativeDepth::Write && passDepth;
        renderer.Draw(call);
        NoteWrites(true, call.State.DepthWrite);
    }
}
