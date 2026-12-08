#include "platform/Restart.hpp"

#include "Log.hpp"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>

namespace runner::platform
{
    int restart([[maybe_unused]] int argc, char** argv)
    {
        std::fflush(nullptr);
        // argv ends with a null, as main receives it.
        execv("/proc/self/exe", argv);
        logLine("bRunner: restart failed: {}", std::strerror(errno));
        return EXIT_FAILURE;
    }
}
