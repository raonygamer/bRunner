#pragma once

#include <runner/LogFeed.hpp>

#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <utility>

namespace runner
{
#ifndef NDEBUG
    // Debug builds only: whether lines start with the seconds since bRunner started, as
    // --log timings asks. Release builds leave the check out of writeLine.
    void setLogTimings(bool timed) noexcept;
    bool logTimings() noexcept;
#endif

    // Writes line where the system shows diagnostics (platform::writeLogLine), and nowhere
    // else.
    void writeLine(std::string_view line);

    // Gives line to the log feed, LogControl's, where it runs (LogControl.cpp).
    void publishLine(LogSource source, std::uint32_t category, std::string_view line);

    // Diagnostics for whoever runs bRunner, a line at a time where the system shows them, and in the
    // log feed.
    template <typename... Arguments>
    void logLine(std::format_string<Arguments...> format, Arguments&&... arguments)
    {
        const std::string line = std::format(format, std::forward<Arguments>(arguments)...);
        writeLine(line);
        publishLine(LogSource::Runner, 0, line);
    }
}
