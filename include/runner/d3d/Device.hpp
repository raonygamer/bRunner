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

#include <atomic>
#include <chrono>
#include <cstdint>
#include <initializer_list>
#include <vector>

namespace runner::d3d
{
    // The library's device, kept by the replacement: the static CDevice the title and the
    // library's remaining functions read, its frame buffers, and the push buffer.
    //
    // The GPU's time, which the library compares with the times its resources were last
    // used at, follows the NV2A layer's progress through the work it was given: a fence
    // is passed once the layer has done the work before it, and with that read the
    // resources that work uses.
    class RUNNER_API Device
    {
    public:
        // Unpaced, swaps do not wait for the presentation interval's vertical blanks.
        Device(bkrnl::Kernel& guestKernel, nv2a::GPUThread& gpuThread, bool pacing);
        ~Device();
        Device(const Device&) = delete;
        Device& operator=(const Device&) = delete;

        // Before the title runs.
        void SetPaced(bool enabled) noexcept
        {
            paced = enabled;
        }

        // The most frames a second swaps go at, waiting in their turn; 0 for no limit. From
        // any thread.
        void SetFrameLimit(std::uint32_t framesPerSecond) noexcept
        {
            frameLimit.store(framesPerSecond, std::memory_order_relaxed);
        }

        // Direct3D_CreateDevice. Returns an HRESULT.
        std::uint32_t Create(bjit::guest::Address presentParameters, std::uint32_t behaviorFlags, bjit::guest::Address returnedDevice);

        // D3D_MakeRequestedSpace: hands the NV2A layer what the title pushed, and returns
        // where to push next, with at least bytes of room.
        bjit::guest::Address MakeSpace(std::uint32_t bytes);
        // CDevice_KickOff: hands the NV2A layer what the title pushed.
        void KickOff();
        // D3D_BlockOnTime: hands it over, and returns once the GPU's time has passed time.
        void BlockOnTime(std::uint32_t time);
        // Whether the title draws its interface from here on; see nv2a::GPU. After what the
        // title pushed so far.
        void SetInterface(bool drawing);
        // Leaves the frame being drawn unshown; see nv2a::GPU. After what the title pushed
        // so far, which may end the frame before.
        void RepeatFrame();
        // Native drawing; see nv2a::GPU. Draws after what the title pushed so far. An image's
        // number, from 1, or 0 before the device is made.
        std::uint32_t CreateNativeImage(render::Extent size);
        void UpdateNativeImage(std::uint32_t image, std::span<const std::byte> texels, std::uint32_t rowPitch);
        void DestroyNativeImage(std::uint32_t image);
        void DrawNative(std::uint32_t image, std::span<const nv2a::NativeVertex> vertices, nv2a::NativeClip clip);

        // D3DDevice_SetRenderTarget: later draws and clears go to target, or the current
        // render target where it is null, and depth, which may be null. Calls the library's
        // helpers that keep the device's bookkeeping through frame.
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

        // D3DDevice_Swap's wait for the last frame shown to have had its presentation
        // interval of vertical blanks, as the library's flips wait on the display. Called by
        // the thread that swaps, without the replacement's lock, before swap.
        void WaitToSwap();
        // D3DDevice_Swap: shows the back buffer. Returns the swaps so far.
        std::uint32_t Swap(std::uint32_t flags);

        // Holds the thread that swaps in WaitToSwap until released, pausing the title at its
        // next frame. From any thread; released before the title is stopped.
        void Hold(bool holding) noexcept
        {
            held.store(holding);
            held.notify_all();
        }

        // The frames swapped so far. From any thread.
        std::uint64_t GetSwaps() const noexcept
        {
            return swaps.load(std::memory_order_relaxed);
        }

    private:
        // Waits for the swap's turn under the frame limit, as Blackout Legacy paced presents.
        void LimitFrames();

        layout::Device& GetState() const noexcept
        {
            return *bjit::guest::ToPointer<layout::Device>(layout::Device::Instance);
        }

        // Takes one of the library's internal references to a resource, as the library does,
        // with one to a surface's parent texture too when it is the surface's first.
        void AddInternalReference(bjit::guest::Address resource);
        // Hands a resource the device is done with back to the library, marked as used up to
        // the device's time.
        void ReleaseInternalReference(bjit::guest::CallFrame& frame, bjit::guest::Address resource);
        // Pushes the state that follows from the surfaces bound: the depth buffer's control
        // bits, the depth and stencil tests, and a pending flip's stall.
        void PushSurfaceState(bjit::guest::Address target, bjit::guest::Address depth);
        // Ends a draw that pushed its vertices, as the library does: clears the drawing
        // flags, and sets the fence they asked for.
        void FinishDraw(bjit::guest::CallFrame& frame);
        // Writes words at the push pointer, making room first when it is past the threshold.
        void Push(std::initializer_list<std::uint32_t> words);

        // The GPU reaches the device's time once the NV2A layer has done the work so far.
        void CompleteWork();
        // A surface the device owns, with one reference of the device's. Fails with 0.
        bjit::guest::Address CreateSurface(std::uint32_t width, std::uint32_t height, Format format);
        void DestroySurface(bjit::guest::Address surface);
        nv2a::ColorSurface ColorSurface(bjit::guest::Address surface) const;
        nv2a::ZetaSurface ZetaSurface(bjit::guest::Address surface) const;
        // The miniport's events, as the library's initialization makes them (0x272F73 to
        // 0x272F95).
        void InitializeEvents();

        bkrnl::Kernel& kernel;
        nv2a::GPUThread& gpu;
        PushBuffer push;
        bjit::guest::Address gpuTime = 0;
        std::vector<bjit::guest::Address> surfaces;
        // Packed vertices of D3DDevice_DrawVerticesUP, kept between draws.
        std::vector<std::uint32_t> packedVertices;
        bool created = false;
        // The next native image's number.
        std::uint32_t nextNativeImage = 1;
        bool paced;
        // The vertical blank the last frame was shown after.
        std::uint64_t shownAt = 0;
        std::atomic<bool> held{ false };
        std::atomic<std::uint32_t> frameLimit{ 0 };
        // When the next swap may go, under the frame limit. On the title's swapping thread.
        std::chrono::steady_clock::time_point nextSwap{};
        std::atomic<std::uint64_t> swaps{ 0 };
        // Last, so that its clock stops before the rest goes.
        VerticalBlank verticalBlank;
    };
}
