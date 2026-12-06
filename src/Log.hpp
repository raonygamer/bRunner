#pragma once

#include <cstdio>
#include <format>
#include <print>
#include <string>
#include <utility>

namespace brunner
{
#ifndef NDEBUG
    // Debug builds only: whether lines start with the seconds since bRunner started, as
    // --log timings asks. Release builds leave the check out of logLine.
    void setLogTimings(bool timed) noexcept;
    bool logTimings() noexcept;
    void writeTimedLine(const std::string& line);
#endif

    // Diagnostics for whoever runs bRunner, a line at a time on standard error.
    template <typename... Arguments>
    void logLine(std::format_string<Arguments...> format, Arguments&&... arguments)
    {
#ifndef NDEBUG
        if (logTimings())
        {
            writeTimedLine(std::format(format, std::forward<Arguments>(arguments)...));
            return;
        }
#endif
        std::println(stderr, format, std::forward<Arguments>(arguments)...);
    }
}
