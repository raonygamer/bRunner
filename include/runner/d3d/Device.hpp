#pragma once

#include <runner/Export.hpp>

#include <runner/d3d/D3DLayout.hpp>
#include <runner/d3d/Format.hpp>
#include <runner/d3d/PushBuffer.hpp>
#include <runner/d3d/VerticalBlank.hpp>
#include <runner/nv2a/GPUThread.hpp>

#include <bjit/guest/HostCall.hpp>
#include <bjit/guest/Memory.hpp>
#include <bkrnl/Kernel.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <initializer_list>
#include <vector>

namespace runner::d3d
{
    /// Maintains the static CDevice shared by the title and the remaining library functions, its frame buffers
    /// and the push buffer.
    ///
    /// The library checks GPU time against each resource's last use. The NV2A layer advances past a fence only
    /// after completing prior work and reading the resources it uses.
    class RUNNER_API Device
    {
    public:
        /// Attaches the device to the guest kernel and the NV2A queue without allocating title memory.
        ///
        /// @param guestKernel Kernel providing storage and events for the lifetime of the device.
        /// @param gpuThread Queue receiving recorded commands, borrowed for the device's lifetime.
        /// @param pacing Whether swaps wait for the presentation interval.
        Device(bkrnl::Kernel& guestKernel, nv2a::GPUThread& gpuThread, bool pacing);
        /// Releases frame surfaces and GPU time storage once the title has stopped using them.
        ~Device();
        /// Prevents sharing ownership of the frame buffers and clock.
        Device(const Device&) = delete;
        /// Keeps the device tied to its original kernel and command queue.
        Device& operator=(const Device&) = delete;

        /// Configures presentation pacing before the title runs.
        ///
        /// @param enabled True to wait for the requested number of display intervals.
        void SetPaced(bool enabled) noexcept
        {
            paced = enabled;
        }

        /// Sets the maximum swap rate from any thread.
        ///
        /// @param framesPerSecond Maximum frames per second, zero to disable the limit.
        void SetFrameLimit(std::uint32_t framesPerSecond) noexcept
        {
            frameLimit.store(framesPerSecond, std::memory_order_relaxed);
        }

        /// Sets, from any thread, the most of its time the GPU spends on the title's frames: swaps wait so that
        /// each frame takes at least its GPU time divided by this share, as the renderer last measured it. Both
        /// this and SetFrameLimit apply.
        ///
        /// @param percent Share of the GPU's time, 1 to 100, or zero for no budget.
        void SetFrameBudget(std::uint32_t percent) noexcept
        {
            frameBudget.store(std::min(percent, 100u), std::memory_order_relaxed);
        }

        /// Initializes the XDK's static CDevice, allocates its surfaces and starts the display clock.
        ///
        /// @param presentParameters Address of the title's D3DPRESENT_PARAMETERS.
        /// @param behaviorFlags Creation flags, of which the device retains D3DCREATE_PUREDEVICE.
        /// @param returnedDevice Optional address receiving the static device pointer on success and zero on
        ///        failure.
        /// @return Success, InvalidCall for a second creation, missing parameters or unsupported buffer format,
        ///         or OutOfMemory on allocation failure.
        std::uint32_t Create(bjit::guest::Address presentParameters, std::uint32_t behaviorFlags, bjit::guest::Address returnedDevice);

        /// Submits outstanding methods, records the fence time and refreshes the device's push pointers.
        ///
        /// @param bytes Requested writable byte count before the threshold.
        /// @return New write cursor, still in the old buffer if growth failed.
        bjit::guest::Address MakeSpace(std::uint32_t bytes);
        /// Submits pending methods and queues the device's current fence time.
        void KickOff();
        /// Submits pending methods and waits until the GPU passes the requested fence or finishes all submitted
        /// work.
        ///
        /// @param time Device time associated with the resource being waited on.
        void BlockOnTime(std::uint32_t time);
        /// Marks subsequent draws as interface or scene work after submitting outstanding methods.
        ///
        /// @note Call on the drawing thread in order with title draws.
        /// @param drawing True to begin drawing the interface, false to resume the scene.
        void SetInterface(bool drawing);
        /// Closes the active render pass and delivers a marker to a registered observer on playback.
        ///
        /// @param observer Recipient registered through the renderer until all submitted work has drained.
        /// @param data Opaque value bytes copied before returning. No marker is sent outside a pass.
        void MarkPass(render::PassObserver& observer, std::span<const std::byte> data);
        /// Keeps the previous frame on display instead of showing the one being drawn.
        ///
        /// @note Call on the drawing thread. Pending methods are submitted first and may end the preceding frame.
        void RepeatFrame();
        /// Reserves an image for native drawing on the drawing thread.
        ///
        /// @param size Image dimensions in pixels.
        /// @return A new nonzero image number, or zero before device creation or for an empty extent.
        std::uint32_t CreateNativeImage(render::Extent size);
        /// Replaces all texels of a native image on the drawing thread.
        ///
        /// @param image Live image number returned by CreateNativeImage.
        /// @param texels BGRA8 rows, copied before the call returns.
        /// @param rowPitch Bytes between the starts of successive rows.
        void UpdateNativeImage(std::uint32_t image, std::span<const std::byte> texels, std::uint32_t rowPitch);
        /// Retires a native image on the drawing thread after its last use.
        ///
        /// @param image Image number that subsequent draws must no longer use.
        void DestroyNativeImage(std::uint32_t image);
        /// Blends textured triangles over the current target after the title's pending methods.
        ///
        /// @note Call on the drawing thread in order with title draws.
        /// @param image Live image number to sample.
        /// @param vertices Three vertices per triangle, copied before return.
        /// @param clip Clipping rectangle in target pixels.
        /// @param depthMode Depth policy for this batch.
        void DrawNative(std::uint32_t image, std::span<const nv2a::NativeVertex> vertices, nv2a::NativeClip clip, nv2a::NativeDepth depthMode = nv2a::NativeDepth::Overlay);

        /// Submits prior work to the old surfaces and updates the library's references, viewport and format for
        /// subsequent draws and clears.
        ///
        /// The NV2A surfaces change only after the library's state helpers return successfully.
        ///
        /// @note D3DDevice_SetRenderTarget acquires the new color reference first at 0x26A443 to 0x26A4EB,
        ///       preserving a target bound again.
        /// @param frame Active call frame used to run the title's bookkeeping routines.
        /// @param target New color surface address, zero to keep the current one.
        /// @param depth New depth and stencil surface address, zero to detach.
        void SetRenderTarget(bjit::guest::CallFrame& frame, bjit::guest::Address target, bjit::guest::Address depth);

        /// Submits a range after the library has pushed its vertex buffer state.
        ///
        /// @param primitive The NV2A primitive type.
        /// @param start The first vertex.
        /// @param count The number of vertices.
        void DrawVertices(std::uint32_t primitive, std::uint32_t start, std::uint32_t count);

        /// Submits indices directly after the library has applied the base vertex.
        ///
        /// @param frame The draw's frame for a pending fence.
        /// @param primitive The NV2A primitive type.
        /// @param count The number of indices.
        /// @param indices The title's 16-bit indices.
        void DrawIndexedVertices(bjit::guest::CallFrame& frame, std::uint32_t primitive, std::uint32_t count, bjit::guest::Address indices);

        /// Packs inline vertices according to the inputs prepared by the library.
        ///
        /// @param frame The draw's frame for a pending fence.
        /// @param primitive The NV2A primitive type.
        /// @param count The number of vertices.
        /// @param vertices The first vertex in the title's stream.
        /// @param stride The bytes between vertices.
        void DrawVerticesUP(bjit::guest::CallFrame& frame, std::uint32_t primitive, std::uint32_t count, bjit::guest::Address vertices, std::uint32_t stride);

        /// Waits for a hold to be released, the frame limit and any remaining display intervals.
        ///
        /// @note Called by the thread that swaps, outside the replacement's lock, before Swap.
        void WaitToSwap();
        /// Submits the pending work and presents the back buffer when the swap finishes.
        ///
        /// @note D3DDevice_Swap marks state dirty at 0x277456. The interrupt at 0x273BC1 to 0x273BEF loads a
        ///       pending gamma ramp for that swap.
        /// @param flags D3DSWAP flags, with zero selecting a copy and finish.
        /// @return Title's count of completed swaps.
        std::uint32_t Swap(std::uint32_t flags);

        /// Pauses or releases the swapping thread at its next wait.
        ///
        /// @note May be called from any thread. Release the hold before stopping the title.
        /// @param holding True to hold swaps, false to wake the swapping thread.
        void Hold(bool holding) noexcept
        {
            held.store(holding);
            held.notify_all();
        }

        /// Reads the host swap count from any thread.
        ///
        /// @return Number of swap calls so far, including calls that did not finish a frame.
        std::uint64_t GetSwaps() const noexcept
        {
            return swaps.load(std::memory_order_relaxed);
        }

    private:
        /// Sleeps until the next scheduled swap, restarting the schedule after long stalls as Blackout Legacy
        /// paced presents.
        void LimitFrames();

        /// Accesses CDevice in the loaded title's memory.
        ///
        /// @return A mutable view valid while the title remains mapped.
        layout::Device& GetState() const noexcept
        {
            return *bjit::guest::ToPointer<layout::Device>(layout::Device::Instance);
        }

        /// Takes a device reference, retaining the parent texture on the first reference to a surface.
        ///
        /// @param resource Nonzero title address of the surface header.
        void AddInternalReference(bjit::guest::Address resource);
        /// Marks the owning resource with the device time and returns a reference to the library.
        ///
        /// @note Texture levels mark their parent at 0x26A477 to 0x26A483.
        /// @param frame Active frame for calling D3D_InternalRelease.
        /// @param resource Address of the outgoing surface, zero for none.
        void ReleaseInternalReference(bjit::guest::CallFrame& frame, bjit::guest::Address resource);
        /// Applies the depth and stencil controls and any pending flip stall.
        ///
        /// @note D3DDevice_SetRenderTarget pushes the controls at 0x26A629 to 0x26A6BB and tests the stall at
        ///       0x26A6C5 to 0x26A6EA.
        /// @param target Color surface to check against the back buffer.
        /// @param depth Depth surface determining the depth mode, zero to disable depth and stencil tests.
        void PushSurfaceState(bjit::guest::Address target, bjit::guest::Address depth);
        /// Clears the draw flags and inserts any requested post-draw fence.
        ///
        /// @param frame Active draw frame used to call D3D_SetFence.
        void FinishDraw(bjit::guest::CallFrame& frame);
        /// Writes a short method sequence, requesting space when the cursor reaches the threshold.
        ///
        /// @param words Method headers and data words that fit within the buffer's slack.
        void Push(std::initializer_list<std::uint32_t> words);

        /// Queues the device time to become visible in title memory after all preceding work.
        void CompleteWork();
        /// Allocates a frame buffer with aligned rows and a library reference held for the device's lifetime.
        ///
        /// @param width Width in pixels.
        /// @param height Height in pixels.
        /// @param format Supported color or depth format to allocate in linear layout.
        /// @return Title address of the new header, zero if either allocation failed.
        bjit::guest::Address CreateSurface(std::uint32_t width, std::uint32_t height, Format format);
        /// Frees both the contiguous pixels and the header of a device-owned surface.
        ///
        /// @param surface Title address returned by CreateSurface.
        void DestroySurface(bjit::guest::Address surface);
        /// Decodes the color target descriptor for the NV2A layer.
        ///
        /// @param surface Address of a title surface header.
        /// @return Pixel memory and color format, or an empty descriptor for zero.
        nv2a::ColorSurface ColorSurface(bjit::guest::Address surface) const;
        /// Decodes the depth and stencil target for the NV2A layer.
        ///
        /// @param surface Address of a title surface header.
        /// @return Pixel memory and depth format, or an empty descriptor for zero.
        nv2a::ZetaSurface ZetaSurface(bjit::guest::Address surface) const;
        /// Initializes both miniport events as signalled notification events with empty wait lists.
        ///
        /// @note The library creates these events at 0x272F73 to 0x272F95.
        void InitializeEvents();

        bkrnl::Kernel& kernel;                      ///< Allocates the device's frame buffers and fence storage.
        nv2a::GPUThread& gpu;                       ///< Queue receiving recorded methods, draws and fence updates.
        PushBuffer push;                            ///< Contiguous title storage for methods from inlined calls.
        bjit::guest::Address gpuTime = 0;           ///< Address at which the GPU publishes completed fence times.
        std::vector<bjit::guest::Address> surfaces; ///< Device-owned frame buffer headers to free at shutdown.
        /// Packed vertices of D3DDevice_DrawVerticesUP, kept between draws.
        std::vector<std::uint32_t> packedVertices;
        bool created = false; ///< Whether the title has successfully created its single device.
        /// The next native image's number.
        std::uint32_t nextNativeImage = 1;
        bool paced; ///< Whether the swapping thread honors the display interval.
        /// The vertical blank the last frame was shown after.
        std::uint64_t shownAt = 0;
        std::atomic<bool> held{ false };            ///< Pause request observed by the swapping thread.
        std::atomic<std::uint32_t> frameLimit{ 0 }; ///< Maximum swaps per second, zero for no rate cap.
        /// Most of the GPU's time, in percent, the title's frames take, zero for no budget.
        std::atomic<std::uint32_t> frameBudget{ 0 };
        /// When the next swap may go, under the frame limit. On the title's swapping thread.
        std::chrono::steady_clock::time_point nextSwap{};
        std::atomic<std::uint64_t> swaps{ 0 }; ///< Host count of swap calls, readable across threads.
        /// Counts display intervals. Declared last so the clock stops before the other members are destroyed.
        VerticalBlank verticalBlank;
    };
}
