#include <runner/platform/Paths.hpp>

#include <cstdlib>
#include <format>
#include <unistd.h>

namespace runner::platform
{
    std::filesystem::path GetExecutablePath()
    {
        std::error_code error;
        return std::filesystem::read_symlink("/proc/self/exe", error);
    }

    std::filesystem::path GetPerfMapPath()
    {
        // The app's own cache folder, which run-as reads: an app has no /tmp.
        const char* directory = std::getenv("BRUNNER_CACHE_DIR");
        const std::filesystem::path cache = directory ? directory : "";
        return cache.empty() ? std::filesystem::path() : cache / std::format("perf-{}.map", getpid());
    }
}
