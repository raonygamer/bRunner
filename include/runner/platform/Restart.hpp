#pragma once

#include <runner/Export.hpp>

namespace runner::platform
{
    /// Requests another run with the same command line once this run has ended.
    ///
    /// @note Any thread can set the request. It stays set for this run.
    RUNNER_API void RequestRestart() noexcept;

    /// Checks for a request to restart at shutdown.
    ///
    /// @return True once any thread has called RequestRestart().
    RUNNER_API bool IsRestartRequested() noexcept;

    /// Restarts bRunner after teardown, preserving the process tracked by launchers such as Steam.
    ///
    /// Linux replaces the current process image. On Windows the original process waits for each child to exit and
    /// starts the next run on its request. Android logs that the user must relaunch the app.
    ///
    /// @param argc Original argument count.
    /// @param argv Original argument vector with a trailing null pointer.
    /// @return No return on successful process replacement. Otherwise the child status, EXIT_SUCCESS for a
    ///         delegated or unsupported restart, or EXIT_FAILURE if startup fails.
    RUNNER_API int Restart(int argc, char** argv);
}
