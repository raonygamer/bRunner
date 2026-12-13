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
    // The display's vertical blank, as the library's GPU miniport kept it from its interrupt
    // (0x273C40): each one counts in the device, sets the device's vertical blank event, which
    // D3DDevice_BlockUntilVerticalBlank waits on, and lets a swap waiting for its turn go on.
    //
    // Nothing paces it yet but a host clock: StartClock stands in for the console's display.
    // A source driven by a real display calls Signal() from its own thread instead, once
    // presentation keeps running at the display's rate whether or not the title has drawn a
    // new frame; until then the title and such a display would wait on each other.
    class RUNNER_API VerticalBlank
    {
    public:
        // The console's display, in NTSC and in PAL-60.
        static constexpr std::chrono::nanoseconds ConsolePeriod{ 1'000'000'000 / 60 };

        explicit VerticalBlank(bkrnl::Kernel& guestKernel);
        // Stops the clock. Waits in progress return.
        ~VerticalBlank();
        VerticalBlank(const VerticalBlank&) = delete;
        VerticalBlank& operator=(const VerticalBlank&) = delete;

        // Starts a host clock signalling every period, once the device exists.
        void StartClock(std::chrono::nanoseconds period);

        // One vertical blank. Safe to call from any thread, once the device exists.
        void Signal();

        // Vertical blanks so far.
        std::uint64_t GetCount() const;

        // Waits until more than target vertical blanks have passed, and returns how many have.
        // Gives up after a few periods, so that a display that stops pacing, or shutdown,
        // cannot hold the title.
        std::uint64_t WaitPast(std::uint64_t target);

    private:
        void RunClock(std::stop_token stop, std::chrono::nanoseconds period);

        bkrnl::Kernel& kernel;
        mutable std::mutex mutex;
        std::condition_variable signalled;
        std::uint64_t count = 0;
        bool reportedCallback = false;
        bool reportedLateWait = false;
        std::jthread clock;
    };
}
