#pragma once

#include <runner/render/Backend.hpp>

namespace runner::render
{
    /// Discards rendering work while preserving the frame and pass structure visible to observers.
    class NullRenderer final : public Backend
    {
    public:
        /// Advertises a target size limit for the title while leaving optional device features disabled.
        ///
        /// @param titleColor Highest title colour precision reported to the recorder.
        explicit NullRenderer(Format titleColor = Format::BGRA8);

        /// Reports the null backend so callers can skip device-dependent work.
        ///
        /// @return Fixed capability set owned by this renderer.
        const Capabilities& GetCapabilities() const noexcept override
        {
            return capabilities;
        }

        /// Accepts the target identifier without allocating an image.
        void CreateTarget(TargetHandle, const TargetDescription&) override
        {
        }

        /// Ignores target retirement because no image was retained.
        void DestroyTarget(TargetHandle) override
        {
        }

        /// Accepts shader creation without compiling or retaining the module.
        void CreateShader(ShaderHandle, ShaderStage, std::span<const std::uint32_t>) override
        {
        }

        /// Discards the retirement request for an unstored shader.
        void DestroyShader(ShaderHandle) override
        {
        }

        /// Skips fallback preparation because no pipelines are compiled.
        void PrepareFallback(ShaderHandle) override
        {
        }

        /// Accepts the texture identifier without allocating storage.
        void CreateTexture(TextureHandle, const TextureDescription&) override
        {
        }

        /// Drops uploaded texels without reading the source range.
        void UpdateTexture(TextureHandle, std::uint32_t, std::uint32_t, std::span<const std::byte>, std::uint32_t) override
        {
        }

        /// Ignores texture retirement because no storage was allocated.
        void DestroyTexture(TextureHandle) override
        {
        }

        /// Leaves the vertex buffer handle without device storage.
        void CreateBuffer(BufferHandle, std::size_t) override
        {
        }

        /// Discards vertex uploads without reading the source bytes.
        void UpdateBuffer(BufferHandle, std::size_t, std::span<const std::byte>) override
        {
        }

        /// Ignores buffer retirement because no storage was allocated.
        void DestroyBuffer(BufferHandle) override
        {
        }

        /// Accepts the frame boundary without acquiring device resources.
        void BeginFrame(const FrameInfo&) override
        {
        }

        /// Leaves observer notifications to Renderer and binds no targets.
        void BeginPass(const PassInfo&) override
        {
        }

        /// Skips clearing the absent attachments.
        void Clear(const PassInfo&, const ClearValues&) override
        {
        }

        /// Consumes no vertex data and emits no pixels.
        void Draw(const PassInfo&, const DrawCall&) override
        {
        }

        /// Ends the logical pass without recording commands.
        void EndPass(const PassInfo&) override
        {
        }

        /// Completes a frame without waiting for a display or submitting work.
        void Present(const PresentInfo&) override
        {
        }

    private:
        Capabilities capabilities; ///< Fixed limits and the device name "none" for runs without graphics.
    };
}
