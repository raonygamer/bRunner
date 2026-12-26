#include <runner/platform/Restart.hpp>

#include <runner/Log.hpp>
#include <runner/platform/Paths.hpp>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>

namespace runner::platform
{
    int Restart([[maybe_unused]] int argc, char** argv)
    {
        std::fflush(nullptr);
        // argv ends with a null, as main receives it.
        const auto executable = GetExecutablePath();
        execv(executable.empty() ? "/proc/self/exe" : executable.c_str(), argv);
        LogLine("bRunner: restart failed: {}", std::strerror(errno));
        return EXIT_FAILURE;
    }
}
