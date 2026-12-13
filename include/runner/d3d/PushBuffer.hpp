#pragma once

#include <runner/Export.hpp>

#include <runner/nv2a/GPUThread.hpp>

#include <bjit/guest/Memory.hpp>
#include <bkrnl/Kernel.hpp>

#include <cstdint>

namespace runner::d3d
{
    /// Owns the title memory into which the Direct3D library's inline calls write methods.
    ///
    /// Making space submits outstanding words and restarts at the base. A kickoff or wait submits the pending
    /// words without rewinding the write cursor.
    class RUNNER_API PushBuffer
    {
    public:
        /// Room the inlined calls may write past the threshold before they check it again.
        static constexpr std::uint32_t Slack = 0x1000;

        /// Attaches an initially empty buffer to the device.
        ///
        /// @param guestKernel Kernel that owns contiguous allocations and must outlive the buffer.
        /// @param gpuThread Consumer of the written methods, borrowed for the buffer's lifetime.
        PushBuffer(bkrnl::Kernel& guestKernel, nv2a::GPUThread& gpuThread);
        /// Returns any allocated storage to the kernel.
        ~PushBuffer();
        /// Prevents two buffers from owning the same allocation.
        PushBuffer(const PushBuffer&) = delete;
        /// Keeps ownership of the allocation and its read position together.
        PushBuffer& operator=(const PushBuffer&) = delete;

        /// Reserves contiguous title memory and resets the read position on success.
        ///
        /// @param requested Desired capacity in bytes, rounded up to a page and at least twice Slack.
        /// @return False if allocation fails, leaving any previous buffer intact.
        bool Allocate(std::uint32_t requested);

        /// Locates the start of the current allocation.
        ///
        /// @return First writable title address, zero before allocation.
        bjit::guest::Address GetBase() const noexcept
        {
            return base;
        }

        /// Locates the upper bound of the allocation.
        ///
        /// @return Address immediately past the final byte.
        bjit::guest::Address GetLimit() const noexcept
        {
            return base + size;
        }

        /// Keeps room for inline writes beyond the cursor check.
        ///
        /// @return Address at which an allocated buffer needs a space check.
        bjit::guest::Address GetThreshold() const noexcept
        {
            return GetLimit() - Slack;
        }

        /// Submits the unread words and advances the read position. A cursor before the read position or beyond
        /// the buffer is logged and adopted without submitting.
        ///
        /// @param push Aligned address just past the methods the title has written.
        void Execute(bjit::guest::Address push);
        /// Submits the pending methods and restarts the stream, growing the buffer if necessary.
        ///
        /// @param push Current write cursor.
        /// @param bytes Minimum writable bytes to reserve before the threshold.
        /// @return The new write cursor. If growth fails, logs the failure and returns the existing base without
        ///         guaranteeing the requested capacity.
        bjit::guest::Address MakeSpace(bjit::guest::Address push, std::uint32_t bytes);

    private:
        bkrnl::Kernel& kernel;         ///< Provider of contiguous title storage.
        nv2a::GPUThread& gpu;          ///< Destination for recorded methods and stream restarts.
        bjit::guest::Address base = 0; ///< Start of the current allocation, zero until allocated.
        std::uint32_t size = 0;        ///< Allocated bytes including Slack.
        /// The first word not handed over yet.
        bjit::guest::Address read = 0;
    };
}
