#pragma once

#include <runner/Export.hpp>

#include <filesystem>
#include <vector>

namespace runner::platform
{
    /// Locates files installed alongside bRunner.
    ///
    /// @return Executable directory, or the current directory if the system cannot supply the base path.
    RUNNER_API std::filesystem::path GetExecutableDirectory();

    /// Finds or creates the cache folder used for compiled shaders and other reusable data.
    ///
    /// @return Cache path in the user data folder, falling back to a sibling of the executable if that folder is
    ///         unavailable. Empty on directory creation failure.
    RUNNER_API std::filesystem::path GetCacheDirectory();

    /// Migrates the title hard disk and caches left by Blackout, the former name of bRunner.
    ///
    /// Existing bRunner directories take precedence. On Android there are no old directories.
    ///
    /// @return New paths of the folders successfully moved, for reporting to the user.
    RUNNER_API std::vector<std::filesystem::path> AdoptBlackoutData();

    /// Locates the process map that gives profilers names for code generated at run time.
    ///
    /// @return The perf map for this process in /tmp on Linux or the app cache on Android. Empty on Windows or if
    ///         the Android cache is unavailable.
    RUNNER_API std::filesystem::path GetPerfMapPath();
}
