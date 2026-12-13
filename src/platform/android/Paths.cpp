#include <runner/platform/Paths.hpp>

#include <format>
#include <unistd.h>

namespace runner::platform
{
    std::vector<std::filesystem::path> AdoptBlackoutData()
    {
        // The app never had another name's data.
        return {};
    }

    std::filesystem::path GetPerfMapPath()
    {
        // The app's own cache folder, which run-as reads: an app has no /tmp.
        const std::filesystem::path cache = GetCacheDirectory();
        return cache.empty() ? std::filesystem::path() : cache / std::format("perf-{}.map", getpid());
    }
}
