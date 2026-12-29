#include <runner/Log.hpp>

#include <runner/platform/LogOutput.hpp>

#include <format>

#ifndef NDEBUG
#include <atomic>
#include <chrono>
#endif

namespace runner
{
#ifndef NDEBUG
    namespace
    {
        /// Time origin for optional diagnostic timestamps.
        const std::chrono::steady_clock::time_point Start = std::chrono::steady_clock::now();
        std::atomic<bool> Timed = false; ///< Whether debug output includes the elapsed time.
    }

    void SetLogTimings(bool timed) noexcept
    {
        Timed.store(timed, std::memory_order_relaxed);
    }

    bool LogTimings() noexcept
    {
        return Timed.load(std::memory_order_relaxed);
    }
#endif

    void WriteLine(std::string_view line)
    {
#ifndef NDEBUG
        if (LogTimings())
        {
            const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - Start).count();
            platform::WriteLogLine(std::format("[{:10.3f}] {}", seconds, line));
            return;
        }
#endif
        platform::WriteLogLine(line);
    }
}
