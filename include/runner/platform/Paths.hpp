#pragma once

#include <runner/Export.hpp>

#include <filesystem>

namespace runner::platform
{
    /// Locates the current executable, without relying on a potentially relative argv[0].
    ///
    /// @return Absolute executable path or an empty path if unavailable.
    RUNNER_API std::filesystem::path GetExecutablePath();

    /// Locates files installed alongside bRunner.
    ///
    /// @return Executable directory, or the current directory if the system cannot supply the base path.
    RUNNER_API std::filesystem::path GetExecutableDirectory();

    /// Locates the process map that gives profilers names for code generated at run time.
    ///
    /// @return The perf map for this process in /tmp on Linux or the app cache on Android. Empty on Windows or if
    ///         the Android cache is unavailable.
    RUNNER_API std::filesystem::path GetPerfMapPath();
}
