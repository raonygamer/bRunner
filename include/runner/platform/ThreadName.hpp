#pragma once

#include <runner/Export.hpp>

#include <string_view>

namespace runner::platform
{
    /// Labels the calling thread for debuggers and profilers.
    ///
    /// @param name Short diagnostic label. The POSIX implementation keeps at most 15 bytes.
    RUNNER_API void NameThisThread(std::string_view name) noexcept;
}
