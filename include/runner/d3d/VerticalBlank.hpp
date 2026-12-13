#pragma once

#include <runner/Export.hpp>

#include <bkrnl/Kernel.hpp>

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>

namespace runner::d3d
{
    /// Counts display intervals, signals the title's display event and wakes swaps waiting for their turn.
    ///
    /// A host clock stands in for the console display. A display thread could call Signal directly once
    /// presentation runs at the display rate even without a new frame. Otherwise the title and the display would
    /// wait on each other.
    ///
    /// @note The GPU miniport interrupt at 0x273C40 updates the device count and sets the event used by
    ///       D3DDevice_BlockUntilVerticalBlank.
    class RUNNER_API VerticalBlank
    {
    public:
        /// Display interval for NTSC and PAL-60.
        static constexpr std::chrono::nanoseconds ConsolePeriod{ 1'000'000'000 / 60 };

        /// Prepares a counter without starting its clock.
        ///
        /// @param guestKernel Kernel that signals the device event and must outlive the clock.
        explicit VerticalBlank(bkrnl::Kernel& guestKernel);
        /// Stops and joins the host clock. Outstanding waits have a bounded timeout.
        ~VerticalBlank();
        /// Prevents duplicating the source of display events.
        VerticalBlank(const VerticalBlank&) = delete;
        /// Keeps waiters associated with the original clock.
        VerticalBlank& operator=(const VerticalBlank&) = delete;

        /// Starts the host display clock once the device and its events exist.
        ///
        /// @param period Positive interval between consecutive signals.
        void StartClock(std::chrono::nanoseconds period);

        /// Counts one display interval, sets the title event and wakes waiting swaps.
        ///
        /// @note Safe on any thread once the device exists. The title's callback cannot run on the clock thread.
        ///       BLACK never calls D3DDevice_SetVerticalBlankCallback at 0xC0FA0.
        void Signal();

        /// Takes a synchronized snapshot of the clock.
        ///
        /// @return Total number of intervals signalled since construction.
        std::uint64_t GetCount() const;

        /// Waits for the counter to pass @p target, with a timeout so a stopped display cannot hold up shutdown.
        ///
        /// @param target Last count too early for the waiting swap.
        /// @return Observed count, which may still be at or below @p target on timeout.
        std::uint64_t WaitPast(std::uint64_t target);

    private:
        /// Signals at fixed deadlines and skips missed intervals after a stall.
        ///
        /// @param stop Cancellation request from the owning thread.
        /// @param period Time between scheduled signals.
        void RunClock(std::stop_token stop, std::chrono::nanoseconds period);

        bkrnl::Kernel& kernel;             ///< Signals the title's notification event.
        mutable std::mutex mutex;          ///< Protects the host count and diagnostic flags.
        std::condition_variable signalled; ///< Wakes swaps to recheck their target count.
        std::uint64_t count = 0;           ///< Display intervals observed by the host, independent of title counter wrap.
        bool reportedCallback = false;     ///< Whether the unsupported callback was already reported.
        bool reportedLateWait = false;     ///< Whether a swap timeout was already reported.
        std::jthread clock;                ///< Host timing thread, empty until StartClock.
    };
}
