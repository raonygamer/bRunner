#pragma once

#include <runner/Export.hpp>

#include <runner/d3d/Device.hpp>
#include <runner/nv2a/GPUThread.hpp>

#include <bjit/HostCall.hpp>
#include <bjit/Recompiler.hpp>
#include <bkrnl/Kernel.hpp>

#include <mutex>
#include <vector>

namespace runner::d3d
{
    // The replacement of the title's Direct3D library. Binds the library functions that
    // reach the GPU's hardware, or that decide what is rendered where, to host functions
    // over the NV2A layer; the rest of the library stays the title's own code, and the
    // methods it writes reach the NV2A layer through the push buffer.
    //
    // The title's threads call it; it serializes them, as one device serves them all.
    class RUNNER_API Direct3D
    {
    public:
        // Unpaced, the title's frames do not wait for the display; see Device.
        Direct3D(bjit::Recompiler& recompiler, bkrnl::Kernel& kernel, nv2a::GPUThread& gpu, bool paced);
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
        void setInterface(bool drawing)
        {
            const std::lock_guard lock(m_Mutex);
            m_Device.setInterface(drawing);
        }

        // See Device. On the thread that draws, in order with its drawing.
        void repeatFrame()
        {
            const std::lock_guard lock(m_Mutex);
            m_Device.repeatFrame();
        }

        // See Device. On the thread that draws, in order with its drawing.
        std::uint32_t createNativeImage(render::Extent size)
        {
            const std::lock_guard lock(m_Mutex);
            return m_Device.createNativeImage(size);
        }

        void updateNativeImage(std::uint32_t image, std::span<const std::byte> texels, std::uint32_t rowPitch)
        {
            const std::lock_guard lock(m_Mutex);
            m_Device.updateNativeImage(image, texels, rowPitch);
        }

        void destroyNativeImage(std::uint32_t image)
        {
            const std::lock_guard lock(m_Mutex);
            m_Device.destroyNativeImage(image);
        }

        void drawNative(std::uint32_t image, std::span<const nv2a::NativeVertex> vertices, nv2a::NativeClip clip)
        {
            const std::lock_guard lock(m_Mutex);
            m_Device.drawNative(image, vertices, clip);
        }

        std::uint64_t swaps() const noexcept
        {
            return m_Device.swaps();
        }

    private:
        template <typename Function>
        void bind(bjit::Address address, bjit::CallingConvention convention, std::uint32_t argumentCount, Function function);

        bjit::Recompiler& m_Recompiler;
        // Of the replaced functions: they leave the x87 alone where the layer works on a
        // thread of its own, and only record what the renderer does there; unthreaded, the
        // renderer's backend runs on the title's thread, a driver among it.
        bjit::HostTraits m_Traits;
        Device m_Device;
        // Recursive, for replacements that call title code which calls another.
        std::recursive_mutex m_Mutex;
        std::vector<bjit::Address> m_Bound;
    };
}
