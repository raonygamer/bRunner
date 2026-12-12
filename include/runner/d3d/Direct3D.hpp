#pragma once

#include <runner/Export.hpp>

#include <runner/d3d/Device.hpp>
#include <runner/nv2a/GPUThread.hpp>

#include <bjit/guest/HostCall.hpp>
#include <bjit/guest/Machine.hpp>
#include <bkrnl/Kernel.hpp>

#include <atomic>
#include <thread>
#include <vector>

namespace runner::d3d
{
    // The replacement of the title's Direct3D library. Binds the library functions that
    // reach the GPU's hardware, or that decide what is rendered where, to host functions
    // over the NV2A layer; the rest of the library stays the title's own code, and the
    // methods it writes reach the NV2A layer through the push buffer.
    //
    // Takes no lock. The Xbox's Direct3D is not thread-safe either: titles call it one call
    // at a time, which BLACK does from its drawing thread, and bRunner's and the runtime's
    // calls are on that thread, in order with its drawing. Debug builds report two threads
    // inside it at once.
    class RUNNER_API Direct3D
    {
    public:
        // Unpaced, the title's frames do not wait for the display; see Device.
        Direct3D(bjit::guest::Machine& recompiler, bkrnl::Kernel& kernel, nv2a::GPUThread& gpu, bool paced);
        // Stops the title first, so that no title thread is inside a replacement.
        ~Direct3D();
        Direct3D(const Direct3D&) = delete;
        Direct3D& operator=(const Direct3D&) = delete;

        // Whether swaps wait for the presentation interval's vertical blanks; see Device.
        // Before the title runs.
        void setPaced(bool paced) noexcept
        {
            m_Device.setPaced(paced);
        }

        // See Device.
        void setFrameLimit(std::uint32_t framesPerSecond) noexcept
        {
            m_Device.setFrameLimit(framesPerSecond);
        }

        // See Device.
        void hold(bool held) noexcept
        {
            m_Device.hold(held);
        }

        // See Device. On the thread that draws, in order with its drawing.
        void setInterface(bool drawing);

        // See Device. On the thread that draws, in order with its drawing.
        void repeatFrame();

        // See Device. On the thread that draws, in order with its drawing.
        std::uint32_t createNativeImage(render::Extent size);

        void updateNativeImage(std::uint32_t image, std::span<const std::byte> texels, std::uint32_t rowPitch);

        void destroyNativeImage(std::uint32_t image);

        void drawNative(std::uint32_t image, std::span<const nv2a::NativeVertex> vertices, nv2a::NativeClip clip);

        std::uint64_t swaps() const noexcept
        {
            return m_Device.swaps();
        }

    private:
        template <typename Function>
        void bind(bjit::guest::Address address, bjit::guest::CallingConvention convention, std::uint32_t argumentCount, Function function);

        bjit::guest::Machine& m_Recompiler;
        Device m_Device;
        // Debug builds check that one thread at a time is inside, with these; the members are
        // in every build, so that the class is the same to modules built either way.
        class Entry;
        std::atomic<std::thread::id> m_Caller;
        std::uint32_t m_Depth = 0;
        std::vector<bjit::guest::Address> m_Bound;
    };
}
