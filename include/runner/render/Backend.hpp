#pragma once

#include <runner/render/DrawTypes.hpp>
#include <runner/render/PassObserver.hpp>
#include <runner/render/RenderTypes.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>

namespace runner::render
{
    /// What a graphics API implements for the renderer abstraction. Renderer calls it, in the
    /// order the NV2A layer recorded its work, on the render thread, one call at a time.
    ///
    /// Objects are created under handles Renderer gives. A backend that cannot create one
    /// leaves its handle unknown: later uses of it find nothing, as uses of a destroyed one
    /// would, and draw without it or not at all.
    ///
    /// Destroying an object a recorded frame uses is deferred by the backend until the frame
    /// has finished on the GPU.
    class Backend
    {
    public:
        /// Releases the device resources owned by the concrete backend.
        virtual ~Backend() = default;
        /// Prevents shared ownership of the device and its live resource tables.
        Backend(const Backend&) = delete;
        /// Prevents overwriting an active backend and its playback state.
        Backend& operator=(const Backend&) = delete;

        /// Reports the features and limits fixed at device creation.
        ///
        /// @return Capabilities owned by the backend and readable from any thread during its lifetime.
        virtual const Capabilities& GetCapabilities() const noexcept = 0;

        /// Makes a render target.
        ///
        /// @param target The handle Renderer gives it.
        /// @param description Its size, format and the title memory it stands for.
        virtual void CreateTarget(TargetHandle target, const TargetDescription& description) = 0;
        /// Destroys a render target, once the frames that use it have finished on the GPU.
        ///
        /// @param target The target; one unknown to the backend is ignored.
        virtual void DestroyTarget(TargetHandle target) = 0;
        /// Makes a shader from a SPIR-V module whose entry point is main.
        ///
        /// @param shader The handle Renderer gives it.
        /// @param stage The stage the module is for.
        /// @param module The module's words, which the backend reads before the call returns.
        virtual void CreateShader(ShaderHandle shader, ShaderStage stage, std::span<const std::uint32_t> module) = 0;
        /// Destroys a shader.
        ///
        /// @param shader The shader; one unknown to the backend is ignored.
        virtual void DestroyShader(ShaderHandle shader) = 0;
        /// Readies a shader that draws give as a fallback, ahead of the first of them, where
        /// the backend reports Capabilities::FallbackShaders.
        ///
        /// @param shader The shader, made before.
        virtual void PrepareFallback(ShaderHandle shader) = 0;
        /// Makes a texture, its texels undefined until updated.
        ///
        /// @param texture The handle Renderer gives it.
        /// @param description Its type, size, levels and format.
        virtual void CreateTexture(TextureHandle texture, const TextureDescription& description) = 0;
        /// Replaces one level of one face or slice range with texels laid out as the texture's
        /// format is, rows @p rowPitch bytes apart. A volume's level takes all of its slices,
        /// each rows × @p rowPitch bytes. Uploads may happen inside a pass.
        ///
        /// @param texture The texture; one unknown to the backend is ignored.
        /// @param level The mipmap level, from 0.
        /// @param face The cube face, from 0 to 5, or 0 for other types.
        /// @param texels The texels, which the backend reads before the call returns.
        /// @param rowPitch The bytes from one row of texels, or of blocks, to the next.
        virtual void UpdateTexture(TextureHandle texture, std::uint32_t level, std::uint32_t face, std::span<const std::byte> texels, std::uint32_t rowPitch) = 0;
        /// Destroys a texture.
        ///
        /// @param texture The texture; one unknown to the backend is ignored.
        virtual void DestroyTexture(TextureHandle texture) = 0;
        /// Makes a buffer of vertex data, only where the backend reports
        /// Capabilities::Buffers.
        ///
        /// @param buffer The handle Renderer gives it.
        /// @param size Its size in bytes, not zero.
        virtual void CreateBuffer(BufferHandle buffer, std::size_t size) = 0;
        /// Replaces bytes of a buffer from @p offset: draws recorded before the update read the
        /// bytes it replaced, and draws after it the new ones. Updates may happen inside a pass.
        ///
        /// @param buffer The buffer; one unknown to the backend is ignored.
        /// @param offset Where in the buffer the bytes go.
        /// @param bytes The bytes, which the backend reads before the call returns.
        virtual void UpdateBuffer(BufferHandle buffer, std::size_t offset, std::span<const std::byte> bytes) = 0;
        /// Destroys a buffer.
        ///
        /// @param buffer The buffer; one unknown to the backend is ignored.
        virtual void DestroyBuffer(BufferHandle buffer) = 0;

        /// Begins a frame, before its first pass or its present.
        ///
        /// @param frame The frame, whose index is GetFrameIndex().
        virtual void BeginFrame(const FrameInfo& frame) = 0;
        /// Begins a pass inside the open frame, into the pass's targets.
        ///
        /// @param pass The pass.
        virtual void BeginPass(const PassInfo& pass) = 0;
        /// Clears parts of the open pass's targets.
        ///
        /// @param pass The open pass.
        /// @param values What to clear, to what, and where.
        virtual void Clear(const PassInfo& pass, const ClearValues& values) = 0;
        /// Draws inside the open pass. The draw's pipeline formats are the pass's.
        ///
        /// @param pass The open pass.
        /// @param call The draw, whose data the backend reads before the call returns.
        virtual void Draw(const PassInfo& pass, const DrawCall& call) = 0;
        /// Ends the open pass.
        ///
        /// @param pass The pass, as BeginPass was given it.
        virtual void EndPass(const PassInfo& pass) = 0;
        /// Ends the frame, showing the present's source.
        ///
        /// @param present The image to show and how, or that the image shown before stays.
        virtual void Present(const PresentInfo& present) = 0;

        /// Releases any backend resources borrowed from this observer before its removal.
        /// @param observer Observer being detached on the playback thread.
        virtual void ReleaseObserver(PassObserver& observer)
        {
            (void)observer;
        }

        /// Counts frames completed by playback, including frames that retained the previous image.
        ///
        /// @return Index of the active frame, or the next frame between presentations.
        std::uint64_t GetFrameIndex() const noexcept
        {
            return frameIndex;
        }

        /// The time the GPU recently spent on a frame, smoothed over a few frames, where the backend reports
        /// Capabilities::FrameTiming.
        ///
        /// @return Busy time per frame, or zero before the first measured frame and without timing.
        /// @note Callable from any thread while the backend lives.
        std::chrono::nanoseconds GetFrameTime() const noexcept
        {
            return std::chrono::nanoseconds(frameTime.load(std::memory_order_relaxed));
        }

    protected:
        /// Starts the backend at frame zero.
        Backend() = default;

        /// Publishes the GPU time measured for a finished frame, which GetFrameTime smooths.
        ///
        /// @param measured Busy time of one frame, on the playback thread.
        void ReportFrameTime(std::chrono::nanoseconds measured) noexcept
        {
            // An eighth of each frame: steady under the usual jitter, settled within a few dozen frames.
            const std::int64_t previous = frameTime.load(std::memory_order_relaxed);
            const std::int64_t next = previous ? previous + (measured.count() - previous) / 8 : measured.count();
            frameTime.store(std::max<std::int64_t>(next, 1), std::memory_order_relaxed);
        }

    private:
        /// Allows playback to advance the frame count after the frame-end callbacks.
        friend class Renderer;

        std::uint64_t frameIndex = 0; ///< The frames presented, which Renderer counts.
        /// Smoothed GPU nanoseconds per frame, zero until measured; written on the playback thread.
        std::atomic<std::int64_t> frameTime{ 0 };
    };
}
