#pragma once

#include <runner/Export.hpp>

#include <cstdio>

namespace runner::platform
{
    /// Checks for ANSI colour support and enables virtual terminal processing on Windows when needed.
    ///
    /// @param stream Open output stream to test.
    /// @return True for a suitable terminal unless the NO_COLOR environment variable is nonempty.
    RUNNER_API bool SupportsColor(std::FILE* stream);
}
