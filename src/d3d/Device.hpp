#pragma once

#include "d3d/D3DLayout.hpp"
#include "d3d/Format.hpp"
#include "d3d/PushBuffer.hpp"
#include "d3d/VerticalBlank.hpp"
#include "nv2a/GPU.hpp"

#include <bjit/HostCall.hpp>
#include <bjit/Memory.hpp>
#include <bkrnl/Kernel.hpp>

#include <cstdint>
#include <initializer_list>
#include <vector>

namespace blackout::d3d
{
    // The library's device, kept by the replacement: the static CDevice the title and the
    // library's remaining functions read, its frame buffers, and the push buffer.
    //
    // The NV2A layer reads the title's resources when it records the work that uses them,
    // so from the title's side the GPU has finished all work it was given: fences are
    // passed as soon as they are set.
    class Device
    {
    public:
        // Unpaced, swaps do not wait for the presentation interval's vertical blanks.
        Device(bkrnl::Kernel& kernel, nv2a::GPU& gpu, bool paced);
        ~Device();
        Device(const Device&) = delete;
        Device& operator=(const Device&) = delete;

        // Direct3D_CreateDevice. Returns an HRESULT.
        std::uint32_t create(bjit::Address presentParameters, std::uint32_t behaviorFlags, bjit::Address returnedDevice);

        // D3D_MakeRequestedSpace: runs what the title pushed, and returns where to push
        // next, with at least bytes of room.
        bjit::Address makeSpace(std::uint32_t bytes);
        // CDevice_KickOff and D3D_BlockOnTime: run what the title pushed.
        void kickOff();

        // D3DDevice_SetRenderTarget: later draws and clears go to target, or the current
        // render target where it is null, and depth, which may be null. Calls the library's
        // helpers that keep the device's bookkeeping through frame.
        void setRenderTarget(bjit::CallFrame& frame, bjit::Address target, bjit::Address depth);

        // D3DDevice_DrawVertices, D3DDevice_DrawIndexedVertices and
        // D3DDevice_DrawVerticesUP: push the state the draw needs through the library's
        // helpers, called through frame, and hand the NV2A layer the draw, with its indices
        // and vertices read from title memory rather than copied into the push buffer.
        void drawVertices(bjit::CallFrame& frame, std::uint32_t primitive, std::uint32_t start, std::uint32_t count);
        void drawIndexedVertices(bjit::CallFrame& frame, std::uint32_t primitive, std::uint32_t count, bjit::Address indices);
        void drawVerticesUP(bjit::CallFrame& frame, std::uint32_t primitive, std::uint32_t count, bjit::Address vertices, std::uint32_t stride);

        // D3DDevice_Swap's wait for the last frame shown to have had its presentation
        // interval of vertical blanks, as the library's flips wait on the display. Called by
        // the thread that swaps, without the replacement's lock, before swap.
        void waitToSwap();
        // D3DDevice_Swap: shows the back buffer. Returns the swaps so far.
        std::uint32_t swap(std::uint32_t flags);

    private:
        layout::Device& state() const noexcept
        {
            return *bjit::toPointer<layout::Device>(layout::Device::Instance);
        }

        // Takes one of the library's internal references to a resource, as the library does,
        // with one to a surface's parent texture too when it is the surface's first.
        void addInternalReference(bjit::Address resource);
        // Hands a resource the device is done with back to the library, marked as used up to
        // the device's time.
        void releaseInternalReference(bjit::CallFrame& frame, bjit::Address resource);
        // Pushes the state that follows from the surfaces bound: the depth buffer's control
        // bits, the depth and stencil tests, and a pending flip's stall.
        void pushSurfaceState(bjit::Address target, bjit::Address depth);
        // Ends a draw that pushed its vertices, as the library does: clears the drawing
        // flags, and sets the fence they asked for.
        void finishDraw(bjit::CallFrame& frame);
        // Writes words at the push pointer, making room first when it is past the threshold.
        void push(std::initializer_list<std::uint32_t> words);

        // The GPU has reached the device's time.
        void completeWork() noexcept;
        // A surface the device owns, with one reference of the device's. Fails with 0.
        bjit::Address createSurface(std::uint32_t width, std::uint32_t height, Format format);
        void destroySurface(bjit::Address surface);
        nv2a::ColorSurface colorSurface(bjit::Address surface) const;
        nv2a::ZetaSurface zetaSurface(bjit::Address surface) const;
        // The miniport's events, as the library's initialization makes them (0x272F73 to
        // 0x272F95).
        void initializeEvents();

        bkrnl::Kernel& m_Kernel;
        nv2a::GPU& m_GPU;
        PushBuffer m_Push;
        bjit::Address m_GPUTime = 0;
        std::vector<bjit::Address> m_Surfaces;
        // Packed vertices of D3DDevice_DrawVerticesUP, kept between draws.
        std::vector<std::uint32_t> m_PackedVertices;
        bool m_Created = false;
        bool m_Paced;
        // The vertical blank the last frame was shown after.
        std::uint64_t m_ShownAt = 0;
        // Last, so that its clock stops before the rest goes.
        VerticalBlank m_VerticalBlank;
    };
}
