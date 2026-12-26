#pragma once

#include <runner/Export.hpp>

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>

namespace runner::platform
{
    /// Diagnostic role of each explicitly named host thread, indexed by native thread ID.
    using ThreadLabels = std::unordered_map<std::uint32_t, std::string>;

    /// @return Thread ID used by host process accounting for the caller.
    RUNNER_API std::uint32_t GetNativeThreadID() noexcept;

    /// Records a role for the lifetime of the thread, leaving its operating system name intact.
    ///
    /// @param name Label for the process inspector.
    RUNNER_API void IdentifyThisThread(std::string_view name);

    /// @return Snapshot of the roles registered by live threads.
    RUNNER_API ThreadLabels GetThreadLabels();

    /// Labels the calling thread for debuggers and profilers.
    ///
    /// @param name Short diagnostic label. The POSIX implementation keeps at most 15 bytes.
    RUNNER_API void NameThisThread(std::string_view name);
}
