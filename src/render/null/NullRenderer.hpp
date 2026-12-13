#pragma once

#include <runner/render/Backend.hpp>

namespace runner::render
{
    // Records nothing. The title runs, and observers see the frame structure, where no
    // other backend is available.
    class NullRenderer final : public Backend
    {
    public:
        NullRenderer();

        const Capabilities& GetCapabilities() const noexcept override
        {
            return capabilities;
        }

        void CreateTarget(TargetHandle, const TargetDescription&) override
        {
        }

        void DestroyTarget(TargetHandle) override
        {
        }

        void CreateShader(ShaderHandle, ShaderStage, std::span<const std::uint32_t>) override
        {
        }

        void DestroyShader(ShaderHandle) override
        {
        }

        void PrepareFallback(ShaderHandle) override
        {
        }

        void CreateTexture(TextureHandle, const TextureDescription&) override
        {
        }

        void UpdateTexture(TextureHandle, std::uint32_t, std::uint32_t, std::span<const std::byte>, std::uint32_t) override
        {
        }

        void DestroyTexture(TextureHandle) override
        {
        }

        void CreateBuffer(BufferHandle, std::size_t) override
        {
        }

        void UpdateBuffer(BufferHandle, std::size_t, std::span<const std::byte>) override
        {
        }

        void DestroyBuffer(BufferHandle) override
        {
        }

        void BeginFrame(const FrameInfo&) override
        {
        }

        void BeginPass(const PassInfo&) override
        {
        }

        void Clear(const PassInfo&, const ClearValues&) override
        {
        }

        void Draw(const PassInfo&, const DrawCall&) override
        {
        }

        void EndPass(const PassInfo&) override
        {
        }

        void Present(const PresentInfo&) override
        {
        }

    private:
        Capabilities capabilities;
    };
}
