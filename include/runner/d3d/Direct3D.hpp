#pragma once

#include <runner/Export.hpp>

#include <runner/d3d/Device.hpp>
#include <runner/nv2a/GPUThread.hpp>

#include <bjit/guest/HostCall.hpp>
#include <bjit/guest/Machine.hpp>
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
        Direct3D(bjit::guest::Machine& guestMachine, bkrnl::Kernel& kernel, nv2a::GPUThread& gpu, bool paced);
        // Stops the title first, so that no title thread is inside a replacement.
        ~Direct3D();
        Direct3D(const Direct3D&) = delete;
        Direct3D& operator=(const Direct3D&) = delete;

        // Whether swaps wait for the presentation interval's vertical blanks; see Device.
        // Before the title runs.
        void SetPaced(bool paced) noexcept
        {
            device.SetPaced(paced);
        }

        // See Device.
        void SetFrameLimit(std::uint32_t framesPerSecond) noexcept
        {
            device.SetFrameLimit(framesPerSecond);
        }

        // See Device.
        void Hold(bool held) noexcept
        {
            device.Hold(held);
        }

        // See Device. On the thread that draws, in order with its drawing.
        void SetInterface(bool drawing);

        // See Device. On the thread that draws, in order with its drawing.
        void RepeatFrame();

        // See Device. On the thread that draws, in order with its drawing.
        std::uint32_t CreateNativeImage(render::Extent size);

        void UpdateNativeImage(std::uint32_t image, std::span<const std::byte> texels, std::uint32_t rowPitch);

        void DestroyNativeImage(std::uint32_t image);

        void DrawNative(std::uint32_t image, std::span<const nv2a::NativeVertex> vertices, nv2a::NativeClip clip);

        std::uint64_t GetSwaps() const noexcept
        {
            return device.GetSwaps();
        }

    private:
        template <typename Function>
        void Bind(bjit::guest::Address address, bjit::guest::CallingConvention convention, std::uint32_t argumentCount, Function function);

        bjit::guest::Machine& machine;
        Device device;
        // Recursive, for replacements that call title code which calls another.
        std::recursive_mutex mutex;
        std::vector<bjit::guest::Address> bound;
    };
}
