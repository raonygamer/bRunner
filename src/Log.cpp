#include "Log.hpp"

#ifndef NDEBUG
#include <atomic>
#include <chrono>

namespace brunner
{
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

    void writeTimedLine(const std::string& line)
    {
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - s_Start).count();
        std::println(stderr, "[{:10.3f}] {}", seconds, line);
    }
}
#endif
