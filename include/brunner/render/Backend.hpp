#pragma once

#include <brunner/render/DrawTypes.hpp>
#include <brunner/render/PassObserver.hpp>
#include <brunner/render/RenderTypes.hpp>

#include <cstddef>
#include <cstdint>
#include <span>

namespace brunner::render
{
    // What a graphics API implements for the renderer abstraction. Renderer calls it, in the
    // order the NV2A layer recorded its work, on the render thread, one call at a time.
    //
    // Objects are created under handles Renderer gives. A backend that cannot create one
    // leaves its handle unknown: later uses of it find nothing, as uses of a destroyed one
    // would, and draw without it or not at all.
    class Backend
    {
    public:
        virtual ~Backend() = default;
        Backend(const Backend&) = delete;
        Backend& operator=(const Backend&) = delete;

        // Fixed once the backend is made, so that any thread may read it.
        virtual const Capabilities& capabilities() const noexcept = 0;

        // Destroying an object a recorded frame uses is deferred by the backend until the
        // frame has finished on the GPU.
        virtual void createTarget(TargetHandle target, const TargetDescription& description) = 0;
        virtual void destroyTarget(TargetHandle target) = 0;
        // A shader is made from a SPIR-V module whose entry point is main.
        virtual void createShader(ShaderHandle shader, ShaderStage stage, std::span<const std::uint32_t> module) = 0;
        virtual void destroyShader(ShaderHandle shader) = 0;
        // Readies a shader that draws give as a fallback, ahead of the first of them, where
        // the backend reports Capabilities::FallbackShaders.
        virtual void prepareFallback(ShaderHandle shader) = 0;
        virtual void createTexture(TextureHandle texture, const TextureDescription& description) = 0;
        // Replaces one level of one face or slice range with texels laid out as the texture's
        // format is, rows rowPitch bytes apart. A volume's level takes all of its slices,
        // each rows × rowPitch bytes. Uploads may happen inside a pass.
        virtual void updateTexture(TextureHandle texture, std::uint32_t level, std::uint32_t face, std::span<const std::byte> texels, std::uint32_t rowPitch) = 0;
        virtual void destroyTexture(TextureHandle texture) = 0;
        // Only where the backend reports Capabilities::Buffers. An update replaces bytes from
        // offset: draws recorded before it read the bytes it replaced, and draws after it the
        // new ones. Updates may happen inside a pass.
        virtual void createBuffer(BufferHandle buffer, std::size_t size) = 0;
        virtual void updateBuffer(BufferHandle buffer, std::size_t offset, std::span<const std::byte> bytes) = 0;
        virtual void destroyBuffer(BufferHandle buffer) = 0;

        // The frame's and passes' borders, with clears and draws inside a pass. A draw's
        // pipeline formats are the pass's.
        virtual void beginFrame(const FrameInfo& frame) = 0;
        virtual void beginPass(const PassInfo& pass) = 0;
        virtual void clear(const PassInfo& pass, const ClearValues& values) = 0;
        virtual void draw(const PassInfo& pass, const DrawCall& call) = 0;
        virtual void endPass(const PassInfo& pass) = 0;
        // Ends the frame, showing the present's source.
        virtual void present(const PresentInfo& present) = 0;

        // The frame being recorded, or the next one between frames: the frames presented.
        std::uint64_t frameIndex() const noexcept
        {
            return m_FrameIndex;
        }

    protected:
        Backend() = default;

    private:
        friend class Renderer;

        std::uint64_t m_FrameIndex = 0;
    };
}
