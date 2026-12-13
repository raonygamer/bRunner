#pragma once

namespace runner::platform
{
    // Asks for bRunner to start again, as it was started, once this run has ended.
    // Thread-safe.
    void RequestRestart() noexcept;

    // Whether a restart was asked for.
    bool IsRestartRequested() noexcept;

    // Starts bRunner again with the command line it was started with, once everything of
    // the run has gone. Launchers such as Steam follow the process they started, so it
    // stays: on Linux, its image is replaced, keeping its ID; on Windows, which cannot, the
    // process first restarted waits for each next run, which it starts as its child, and
    // a child that restarts only tells it to. Returns the exit status where the process
    // goes on, EXIT_FAILURE where the restart could not start.
    int Restart(int argc, char** argv);
}
