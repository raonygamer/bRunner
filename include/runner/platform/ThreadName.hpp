#pragma once

#include <runner/Export.hpp>

#include <string_view>

namespace runner::platform
{
    // Names the calling thread for debuggers and profilers. Some systems keep only the
    // first 15 characters.
    RUNNER_API void nameThisThread(std::string_view name) noexcept;
}
