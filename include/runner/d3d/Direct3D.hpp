#pragma once

#include <runner/Export.hpp>

#include <runner/d3d/Device.hpp>
#include <runner/nv2a/GPUThread.hpp>

#include <bjit/guest/HostCall.hpp>
#include <bjit/guest/Machine.hpp>
#include <bkrnl/Kernel.hpp>

#include <mutex>
#include <vector>

/// Replaces the display and GPU-facing portions of the Xbox Direct3D library.
namespace runner::d3d
{
    /// Binds the library functions that reach GPU hardware or determine what renders where to host functions over
    /// the NV2A layer. Remaining library code runs on the title and sends methods through the push buffer.
    ///
    /// @note All title threads share a device. Replacements serialize their access to it.
    class RUNNER_API Direct3D
    {
    public:
        /// Binds the XDK entry points and draw submission sites to a shared device.
        ///
        /// @note The machine, kernel and GPU thread must outlive these bindings.
        /// @param guestMachine Machine executing the title's library.
        /// @param kernel Kernel providing device memory and display events.
        /// @param gpu Queue receiving the title's NV2A methods.
        /// @param paced Whether swaps wait for the display interval.
        Direct3D(bjit::guest::Machine& guestMachine, bkrnl::Kernel& kernel, nv2a::GPUThread& gpu, bool paced);
        /// Stops the title and waits for all replacement calls to exit before removing the bindings.
        ~Direct3D();
        /// Prevents duplicating bindings that capture the original device.
        Direct3D(const Direct3D&) = delete;
        /// Preserves the machine and device referenced by bound calls.
        Direct3D& operator=(const Direct3D&) = delete;

        /// Selects display pacing before the title starts.
        ///
        /// @param paced True to wait for the presentation interval's vertical blanks.
        void SetPaced(bool paced) noexcept
        {
            device.SetPaced(paced);
        }

        /// Sets the maximum swap rate from any thread.
        ///
        /// @param framesPerSecond Maximum frames per second, zero to disable the limit.
        void SetFrameLimit(std::uint32_t framesPerSecond) noexcept
        {
            device.SetFrameLimit(framesPerSecond);
        }

        /// Sets, from any thread, the most of its time the GPU spends on the title's frames.
        ///
        /// @param percent Share of the GPU's time, 1 to 100, or zero for no budget.
        void SetFrameBudget(std::uint32_t percent) noexcept
        {
            device.SetFrameBudget(percent);
        }

        /// Pauses or releases the swapping thread at its next wait.
        ///
        /// @note May be called from any thread. Release the hold before stopping the title.
        /// @param held True to hold swaps, false to wake the swapping thread.
        void Hold(bool held) noexcept
        {
            device.Hold(held);
        }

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

        /// Reads the host swap count from any thread.
        ///
        /// @return Number of swap calls so far, including calls that did not finish a frame.
        std::uint64_t GetSwaps() const noexcept
        {
            return device.GetSwaps();
        }

    private:
        /// Installs a serialized library replacement and records its address for removal.
        ///
        /// @tparam Function Callable accepting the active guest call frame.
        /// @param address Address of the library entry or submission site.
        /// @param convention Guest argument and stack cleanup convention.
        /// @param argumentCount Number of arguments on the guest stack.
        /// @param function Handler moved into the binding and invoked under the recursive device lock.
        template <typename Function>
        void Bind(bjit::guest::Address address, bjit::guest::CallingConvention convention, std::uint32_t argumentCount, Function function);

        bjit::guest::Machine& machine; ///< Owner of the title's call bindings.
        Device device;                 ///< Shared state used by all title threads.
        /// Serializes device access while allowing title helpers to reenter another replacement.
        std::recursive_mutex mutex;
        std::vector<bjit::guest::Address> bound; ///< Addresses to unbind once the title has stopped.
    };
}
