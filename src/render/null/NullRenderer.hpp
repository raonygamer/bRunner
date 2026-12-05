#pragma once

#include <brunner/render/Backend.hpp>

namespace brunner::render
{
    // Records nothing. The title runs, and observers see the frame structure, where no
    // other backend is available.
    class NullRenderer final : public Backend
    {
    public:
        NullRenderer();

        const Capabilities& capabilities() const noexcept override
        {
            return m_Capabilities;
        }

        void createTarget(TargetHandle, const TargetDescription&) override
        {
        }

        void destroyTarget(TargetHandle) override
        {
        }

        void createShader(ShaderHandle, ShaderStage, std::span<const std::uint32_t>) override
        {
        }

        void destroyShader(ShaderHandle) override
        {
        }

        void prepareFallback(ShaderHandle) override
        {
        }

        void createTexture(TextureHandle, const TextureDescription&) override
        {
        }

        void updateTexture(TextureHandle, std::uint32_t, std::uint32_t, std::span<const std::byte>, std::uint32_t) override
        {
        }

        void destroyTexture(TextureHandle) override
        {
        }

        void createBuffer(BufferHandle, std::size_t) override
        {
        }

        void updateBuffer(BufferHandle, std::size_t, std::span<const std::byte>) override
        {
        }

        void destroyBuffer(BufferHandle) override
        {
        }

        void beginFrame(const FrameInfo&) override
        {
        }

        void beginPass(const PassInfo&) override
        {
        }

        void clear(const PassInfo&, const ClearValues&) override
        {
        }

        void draw(const PassInfo&, const DrawCall&) override
        {
        }

        void endPass(const PassInfo&) override
        {
        }

        void present(const PresentInfo&) override
        {
        }

    private:
        Capabilities m_Capabilities;
    };
}
