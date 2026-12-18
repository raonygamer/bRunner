#include "render/DirectOutput.hpp"
#include "render/NativeDraw.hpp"

#include <algorithm>
#include <utility>

namespace runner::render
{
    void Renderer::SetDirectShaders(ShaderHandle vertex, ShaderHandle fragment)
    {
        if (!threaded || direct || !vertex || !fragment)
        {
            return;
        }
        // Finish the shader uploads before a producer can wake playback without a title batch.
        Finish();
        direct = std::make_unique<DirectOutput>();
        direct->Vertex = vertex;
        direct->Fragment = fragment;
        direct->Target = TargetHandle{ nextTarget++ };
        direct->Texture = TextureHandle{ nextTexture++ };
    }

    bool Renderer::SubmitDirect(std::shared_ptr<const DirectFrame> picture)
    {
        if (!direct)
        {
            return false;
        }
        if (picture)
        {
            const auto valid = [limit = GetCapabilities().MaxTargetSize](Extent size)
            {
                return size.Width && size.Height && size.Width <= limit && size.Height <= limit;
            };
            const auto& image = picture->Image;
            if (!valid(picture->Size) || !image || !valid(image->Size) ||
                image->Texels.size() != std::size_t{ image->Size.Width } * image->Size.Height * 4)
            {
                return false;
            }
            for (const auto& run : picture->Batches)
            {
                const Rect& clip = run.Clip;
                if (run.First > picture->Vertices.size() || run.Count > picture->Vertices.size() - run.First || !run.Count || run.Count % 3 ||
                    clip.X < 0 || clip.Y < 0 || !clip.Width || !clip.Height || clip.Width > picture->Size.Width || clip.Height > picture->Size.Height ||
                    static_cast<std::uint32_t>(clip.X) > picture->Size.Width - clip.Width || static_cast<std::uint32_t>(clip.Y) > picture->Size.Height - clip.Height)
                {
                    return false;
                }
            }
        }
        {
            std::scoped_lock lock(mutex);
            pendingPicture.swap(picture);
            pictureChanged = true;
        }
        queueChanged.notify_all();
        return true;
    }

    void Renderer::ReleaseDirect()
    {
        if (SubmitDirect({}))
        {
            std::unique_lock lock(mutex);
            queueChanged.wait(lock, [this]
            {
                return !pictureChanged && !drawingPicture;
            });
        }
    }

    void Renderer::ShowDirect(const std::shared_ptr<const DirectFrame>& picture)
    {
        DirectOutput& output = *direct;
        output.Visible = picture != nullptr;
        if (!picture)
        {
            output.Image.reset();
            return;
        }
        Backend& device = *backend;
        // A long title frame can span batches. Preserve its attachments and logical pass across
        // this submission. Observers see only the original title boundaries.
        if (playback.Pass)
        {
            device.EndPass(*playback.Pass);
        }
        if (!playback.FrameOpen)
        {
            device.BeginFrame({ device.frameIndex });
        }
        if (output.Size != picture->Size)
        {
            if (output.Size.Width)
            {
                device.DestroyTarget(output.Target);
            }
            output.Size = picture->Size;
            device.CreateTarget(output.Target, { .Size = output.Size, .PixelFormat = Format::BGRA8 });
        }
        if (output.Image != picture->Image)
        {
            const auto& image = *picture->Image;
            if (output.TextureSize != image.Size)
            {
                if (output.TextureSize.Width)
                {
                    device.DestroyTexture(output.Texture);
                }
                device.CreateTexture(output.Texture, { .Size = image.Size });
                output.TextureSize = image.Size;
            }
            device.UpdateTexture(output.Texture, 0, 0, image.Texels, image.Size.Width * 4);
            output.Image = picture->Image;
        }

        const PassInfo surface{ .Frame = device.frameIndex, .Color = output.Target, .Depth = {}, .Size = output.Size };
        device.BeginPass(surface);
        device.Clear(surface, { .Color = true, .Area = { 0, 0, output.Size.Width, output.Size.Height } });
        // Composite from the completed colour pass, never from a partially written title
        // attachment or the preceding inspector frame. Fit at the original display aspect.
        const Extent view = playback.FilterSize;
        if (view.Width && view.Height)
        {
            const float width = static_cast<float>(output.Size.Width);
            const float height = static_cast<float>(output.Size.Height);
            const float ratio = output.Aspect > 0.f ? output.Aspect : static_cast<float>(view.Width) / static_cast<float>(view.Height);
            const float fitted = std::min(width, height * ratio);
            const float left = (width - fitted) * .5f;
            const float top = (height - fitted / ratio) * .5f;
            const float right = width - left;
            const float bottom = height - top;
            const std::array<NativeVertex, 6> quad = { { { left, top, 0, 0 }, { right, top, 1, 0 }, { left, bottom, 0, 1 }, { left, bottom, 0, 1 }, { right, top, 1, 0 }, { right, bottom, 1, 1 } } };
            DrawCall background;
            std::array<float, 4> mapping;
            PrepareNativeDraw(background, mapping, output.Vertex, output.Fragment, Format::BGRA8, Format::Unknown, output.Size, output.Size, { 0, 0, output.Size.Width, output.Size.Height }, quad, {});
            background.Pipeline.Blend.Enable = false;
            background.Textures[0].Target = filterTarget;
            device.Draw(surface, background);
        }
        for (const auto& run : picture->Batches)
        {
            DrawCall call;
            std::array<float, 4> mapping;
            PrepareNativeDraw(call, mapping, output.Vertex, output.Fragment, Format::BGRA8, Format::Unknown, output.Size, output.Size, run.Clip, std::span(picture->Vertices).subspan(run.First, run.Count), output.Texture);
            device.Draw(surface, call);
        }
        device.EndPass(surface);
        PresentInfo present{ .Frame = device.frameIndex, .Source = output.Target, .Size = output.Size, .VerticalSync = verticalSync.load(std::memory_order_relaxed) };
        EncodeHDR(device, present, Encoding(device));
        device.Present(present);
        device.frameIndex++;
        if (playback.FrameOpen)
        {
            device.BeginFrame({ device.frameIndex });
            if (playback.Pass)
            {
                device.BeginPass(*playback.Pass);
            }
        }
    }
}
