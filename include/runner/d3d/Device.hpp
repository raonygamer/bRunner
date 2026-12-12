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
        Device(bkrnl::Kernel& kernel, nv2a::GPUThread& gpu, bool paced);
        ~Device();
        Device(const Device&) = delete;
        Device& operator=(const Device&) = delete;

        // Before the title runs.
        void setPaced(bool paced) noexcept
        {
            m_Paced = paced;
        }

        // The most frames a second swaps go at, waiting in their turn; 0 for no limit. From
        // any thread.
        void setFrameLimit(std::uint32_t framesPerSecond) noexcept
        {
            m_FrameLimit.store(framesPerSecond, std::memory_order_relaxed);
        }

        // Direct3D_CreateDevice. Returns an HRESULT.
        std::uint32_t create(bjit::guest::Address presentParameters, std::uint32_t behaviorFlags, bjit::guest::Address returnedDevice);

        // D3D_MakeRequestedSpace: hands the NV2A layer what the title pushed, and returns
        // where to push next, with at least bytes of room.
        bjit::guest::Address makeSpace(std::uint32_t bytes);
        // CDevice_KickOff: hands the NV2A layer what the title pushed.
        void kickOff();
        // D3D_BlockOnTime: hands it over, and returns once the GPU's time has passed time.
        void blockOnTime(std::uint32_t time);
        // Whether the title draws its interface from here on; see nv2a::GPU. After what the
        // title pushed so far.
        void setInterface(bool drawing);
        // Leaves the frame being drawn unshown; see nv2a::GPU. After what the title pushed
        // so far, which may end the frame before.
        void repeatFrame();
        // Native drawing; see nv2a::GPU. Draws after what the title pushed so far. An image's
        // number, from 1, or 0 before the device is made.
        std::uint32_t createNativeImage(render::Extent size);
        void updateNativeImage(std::uint32_t image, std::span<const std::byte> texels, std::uint32_t rowPitch);
        void destroyNativeImage(std::uint32_t image);
        void drawNative(std::uint32_t image, std::span<const nv2a::NativeVertex> vertices, nv2a::NativeClip clip);

        // D3DDevice_SetRenderTarget: later draws and clears go to target, or the current
        // render target where it is null, and depth, which may be null. Calls the library's
        // helpers that keep the device's bookkeeping through frame.
        void setRenderTarget(bjit::guest::CallFrame& frame, bjit::guest::Address target, bjit::guest::Address depth);

        // D3DDevice_DrawVertices, D3DDevice_DrawIndexedVertices and
        // D3DDevice_DrawVerticesUP: push the state the draw needs through the library's
        // helpers, called through frame, and hand the NV2A layer the draw. Its indices and
        // the vertices of D3DDevice_DrawVerticesUP, which the library copies into the push
        // buffer, the NV2A layer takes as the call returns instead.
        void drawVertices(bjit::guest::CallFrame& frame, std::uint32_t primitive, std::uint32_t start, std::uint32_t count);
        void drawIndexedVertices(bjit::guest::CallFrame& frame, std::uint32_t primitive, std::uint32_t count, bjit::guest::Address indices);
        void drawVerticesUP(bjit::guest::CallFrame& frame, std::uint32_t primitive, std::uint32_t count, bjit::guest::Address vertices, std::uint32_t stride);

        // D3DDevice_Swap's wait for the last frame shown to have had its presentation
        // interval of vertical blanks, as the library's flips wait on the display. Called by
        // the thread that swaps, without the replacement's lock, before swap.
        void waitToSwap();
        // D3DDevice_Swap: shows the back buffer. Returns the swaps so far.
        std::uint32_t swap(std::uint32_t flags);

        // Holds the thread that swaps in waitToSwap until released, pausing the title at its
        // next frame. From any thread; released before the title is stopped.
        void hold(bool held) noexcept
        {
            m_Held.store(held);
            m_Held.notify_all();
        }

        // The frames swapped so far. From any thread.
        std::uint64_t swaps() const noexcept
        {
            return m_Swaps.load(std::memory_order_relaxed);
        }

    private:
        // Waits for the swap's turn under the frame limit, as Blackout Legacy paced presents.
        void limitFrames();

        layout::Device& state() const noexcept
        {
            return *bjit::guest::ToPointer<layout::Device>(layout::Device::Instance);
        }

        // Takes one of the library's internal references to a resource, as the library does,
        // with one to a surface's parent texture too when it is the surface's first.
        void addInternalReference(bjit::guest::Address resource);
        // Hands a resource the device is done with back to the library, marked as used up to
        // the device's time.
        void releaseInternalReference(bjit::guest::CallFrame& frame, bjit::guest::Address resource);
        // Pushes the state that follows from the surfaces bound: the depth buffer's control
        // bits, the depth and stencil tests, and a pending flip's stall.
        void pushSurfaceState(bjit::guest::Address target, bjit::guest::Address depth);
        // Ends a draw that pushed its vertices, as the library does: clears the drawing
        // flags, and sets the fence they asked for.
        void finishDraw(bjit::guest::CallFrame& frame);
        // Writes words at the push pointer, making room first when it is past the threshold.
        void push(std::initializer_list<std::uint32_t> words);

        // The GPU reaches the device's time once the NV2A layer has done the work so far.
        void completeWork();
        // A surface the device owns, with one reference of the device's. Fails with 0.
        bjit::guest::Address createSurface(std::uint32_t width, std::uint32_t height, Format format);
        void destroySurface(bjit::guest::Address surface);
        nv2a::ColorSurface colorSurface(bjit::guest::Address surface) const;
        nv2a::ZetaSurface zetaSurface(bjit::guest::Address surface) const;
        // The miniport's events, as the library's initialization makes them (0x272F73 to
        // 0x272F95).
        void initializeEvents();

        bkrnl::Kernel& m_Kernel;
        nv2a::GPUThread& m_GPU;
        PushBuffer m_Push;
        bjit::guest::Address m_GPUTime = 0;
        std::vector<bjit::guest::Address> m_Surfaces;
        // Packed vertices of D3DDevice_DrawVerticesUP, kept between draws.
        std::vector<std::uint32_t> m_PackedVertices;
        bool m_Created = false;
        // The next native image's number.
        std::uint32_t m_NextNativeImage = 1;
        bool m_Paced;
        // The vertical blank the last frame was shown after.
        std::uint64_t m_ShownAt = 0;
        std::atomic<bool> m_Held{ false };
        std::atomic<std::uint32_t> m_FrameLimit{ 0 };
        // When the next swap may go, under the frame limit. On the title's swapping thread.
        std::chrono::steady_clock::time_point m_NextSwap{};
        std::atomic<std::uint64_t> m_Swaps{ 0 };
        // Last, so that its clock stops before the rest goes.
        VerticalBlank m_VerticalBlank;
    };
}
