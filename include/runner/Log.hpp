#pragma once

#include <runner/Export.hpp>
#include <runner/LogFeed.hpp>

#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <utility>

namespace runner
{
#ifndef NDEBUG
    /// Controls elapsed-time prefixes in debug builds.
    ///
    /// @param timed Whether to prefix each diagnostic with seconds since startup.
    RUNNER_API void SetLogTimings(bool timed) noexcept;
    /// Checks the current timestamp setting.
    ///
    /// @return True if debug lines include elapsed time.
    RUNNER_API bool LogTimings() noexcept;
#endif

    /// Writes to the platform diagnostic output only.
    ///
    /// @param line Formatted message without a line terminator.
    RUNNER_API void WriteLine(std::string_view line);

    /// Copies a line into the active log feed if one exists.
    ///
    /// @param source Library or module emitting the message.
    /// @param category Source-specific category or zero.
    /// @param line Untagged message to retain.
    RUNNER_API void PublishLine(LogSource source, std::uint32_t category, std::string_view line);

    /// Formats one message for both the terminal and the in-process log feed.
    ///
    /// @tparam Arguments Types checked against the format string.
    /// @param format Compile-time checked format.
    /// @param arguments Values interpolated into the message.
    template <typename... Arguments>
    void LogLine(std::format_string<Arguments...> format, Arguments&&... arguments)
    {
        const std::string line = std::format(format, std::forward<Arguments>(arguments)...);
        WriteLine(line);
        PublishLine(LogSource::Runner, 0, line);
    }
}
