#pragma once

#include <runner/Export.hpp>

#include <filesystem>
#include <vector>

namespace runner::platform
{
    // The folder bRunner's executable is in, or the current folder where the system does
    // not say.
    RUNNER_API std::filesystem::path GetExecutableDirectory();

    // A folder bRunner keeps caches in, such as compiled shaders, made if missing: in the
    // user's own data folder, or beside the executable where the system has none. Empty
    // where no folder can be made.
    RUNNER_API std::filesystem::path GetCacheDirectory();

    // Moves the folders bRunner kept its data in while it was named Blackout, the title's
    // hard disk and the caches, to bRunner's, unless bRunner has its own already. Returns
    // what it moved, to tell the user.
    RUNNER_API std::vector<std::filesystem::path> AdoptBlackoutData();

    // Where profilers look for the names of code generated at run time: perf's
    // /tmp/perf-<pid>.map on Linux, empty elsewhere.
    RUNNER_API std::filesystem::path GetPerfMapPath();
}
