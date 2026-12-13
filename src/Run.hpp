#pragma once

#include <runner/Export.hpp>

namespace runner
{
    /// Runs the host and handles any restart after subsystem teardown.
    ///
    /// @param argc Argument count including the program name.
    /// @param argv Original process arguments, also passed to a requested restart.
    /// @return The process exit status, including a requested restart.
    RUNNER_API int Run(int argc, char** argv);
}
