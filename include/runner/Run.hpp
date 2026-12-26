#pragma once

#include <runner/Export.hpp>

namespace runner
{
    /// Receives a startup diagnostic when the launcher has its own way to show it.
    using StartupError = void (*)(const char* message);

    /// Runs the host and handles any restart after subsystem teardown.
    ///
    /// @param argc Argument count including the program name.
    /// @param argv Original process arguments, also passed to a requested restart.
    /// @param report Optional launcher notification, called once after teardown for a bootstrap failure.
    /// @return The process exit status, including a requested restart.
    RUNNER_API int Run(int argc, char** argv, StartupError report = nullptr);
}
