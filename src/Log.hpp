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
    // --log timings asks. Release builds leave the check out of WriteLine.
    void SetLogTimings(bool timed) noexcept;
    bool LogTimings() noexcept;
#endif

    // Writes line where the system shows diagnostics (platform::WriteLogLine), and nowhere
    // else.
    void WriteLine(std::string_view line);

    // Gives line to the log feed, LogControl's, where it runs (LogControl.cpp).
    void PublishLine(LogSource source, std::uint32_t category, std::string_view line);

    // Diagnostics for whoever runs bRunner, a line at a time where the system shows them, and in the
    // log feed.
    template <typename... Arguments>
    void LogLine(std::format_string<Arguments...> format, Arguments&&... arguments)
    {
        const std::string line = std::format(format, std::forward<Arguments>(arguments)...);
        WriteLine(line);
        PublishLine(LogSource::Runner, 0, line);
    }
}
