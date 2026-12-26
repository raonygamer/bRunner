#include <runner/d3d/VerticalBlank.hpp>

#include <runner/Log.hpp>
#include <runner/d3d/D3DLayout.hpp>
#include <runner/platform/ThreadName.hpp>

#include <atomic>
#include <cstddef>

namespace runner::d3d
{
    /// Timing limits for the host display clock.
    namespace
    {
        /// How long a swap waits for a vertical blank before going on without one.
        constexpr std::chrono::milliseconds LongestWait{ 100 };
    }

    VerticalBlank::VerticalBlank(bkrnl::Kernel& guestKernel) :
        kernel(guestKernel)
    {
    }

    VerticalBlank::~VerticalBlank()
    {
        clock = {};
    }

    void VerticalBlank::StartClock(std::chrono::nanoseconds period)
    {
        clock = std::jthread([this, period](std::stop_token stop)
        {
            platform::NameThisThread("VBlank Thread");
            RunClock(stop, period);
        });
    }

    void VerticalBlank::Signal()
    {
        auto& device = *bjit::guest::ToPointer<layout::Device>(layout::Device::Instance);
        std::atomic_ref(device.VerticalBlankCount).fetch_add(1, std::memory_order_relaxed);
        kernel.SetEventObject(layout::Device::Instance + offsetof(layout::Device, VerticalBlankEvent));
        bool reportCallback = false;
        {
            std::scoped_lock lock(mutex);
            count++;
            // The callback is title code, which only a title thread can run; BLACK never
            // sets one.
            if (!reportedCallback && std::atomic_ref(device.VerticalBlankCallback).load(std::memory_order_relaxed))
            {
                reportedCallback = reportCallback = true;
            }
        }
        signalled.notify_all();
        if (reportCallback)
        {
            LogLine("d3d: vertical blank callback set, not called");
        }
    }

    std::uint64_t VerticalBlank::GetCount() const
    {
        std::scoped_lock lock(mutex);
        return count;
    }

    std::uint64_t VerticalBlank::WaitPast(std::uint64_t target)
    {
        std::unique_lock lock(mutex);
        if (!signalled.wait_for(lock, LongestWait, [&]
        {
            return count > target;
        }) &&
            !reportedLateWait)
        {
            reportedLateWait = true;
            LogLine("d3d: no vertical blank for {} ms, swapping without", LongestWait.count());
        }
        return count;
    }

    void VerticalBlank::RunClock(std::stop_token stop, std::chrono::nanoseconds period)
    {
        using Clock = std::chrono::steady_clock;
        auto next = Clock::now() + period;
        while (!stop.stop_requested())
        {
            std::this_thread::sleep_until(next);
            Signal();
            next += period;
            // After a stall, such as the process being stopped, the display goes on from
            // now rather than catching up with blanks that never were.
            if (const auto now = Clock::now(); next < now)
            {
                next = now + period;
            }
        }
    }
}
