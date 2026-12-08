#pragma once

#include <string_view>

namespace runner::platform
{
    // Writes a log line where the system shows a program's diagnostics: standard error, or on
    // Android, where a program has none, the system log under the tag bRunner.
    void writeLogLine(std::string_view line);
}
