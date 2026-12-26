#pragma once

#include <runner/Export.hpp>

#include <string_view>

namespace runner::platform
{
    /// Writes a diagnostic to standard error or to the Android system log under the bRunner tag.
    ///
    /// @param line Text of one message without a terminating newline.
    RUNNER_API void WriteLogLine(std::string_view line);
}
