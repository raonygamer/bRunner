#include "Log.hpp"

#include "platform/LogOutput.hpp"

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
        // As the library loads, at bRunner's start.
        const std::chrono::steady_clock::time_point s_Start = std::chrono::steady_clock::now();
        std::atomic<bool> s_Timed = false;
    }

    void setLogTimings(bool timed) noexcept
    {
        s_Timed.store(timed, std::memory_order_relaxed);
    }

    bool logTimings() noexcept
    {
        return s_Timed.load(std::memory_order_relaxed);
    }
#endif

    void writeLine(std::string_view line)
    {
#ifndef NDEBUG
        if (logTimings())
        {
            const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - s_Start).count();
            platform::writeLogLine(std::format("[{:10.3f}] {}", seconds, line));
            return;
        }
#endif
        platform::writeLogLine(line);
    }
}
