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
        return std::format("/tmp/perf-{}.map", getpid());
    }
}
