#include <runner/platform/Paths.hpp>

#include <cstdlib>
#include <format>
#include <unistd.h>

namespace runner::platform
{
    std::filesystem::path GetExecutablePath()
    {
        // A deployment can replace the executable while a runtime is running.
        // Keep the launch path, even if /proc/self/exe later names a moved inode.
        static const auto Executable = []
        {
            std::error_code error;
            return std::filesystem::read_symlink("/proc/self/exe", error);
        }();
        return Executable;
    }

    std::filesystem::path GetPerfMapPath()
    {
        return std::format("/tmp/perf-{}.map", getpid());
    }
}
