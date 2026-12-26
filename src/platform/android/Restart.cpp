#include <runner/platform/Restart.hpp>

#include <runner/Log.hpp>

#include <cstdio>
#include <cstdlib>

namespace runner::platform
{
    int Restart([[maybe_unused]] int argc, [[maybe_unused]] char** argv)
    {
        std::fflush(nullptr);
        // The process is the app's, started by the system, not one bRunner can start again.
        LogLine("bRunner: restart unavailable on Android; start bRunner again");
        return EXIT_SUCCESS;
    }
}
