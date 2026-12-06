#pragma once

namespace brunner::platform
{
    // Asks for bRunner to start again, as it was started, once this run has ended.
    // Thread-safe.
    void requestRestart() noexcept;

    // Whether a restart was asked for.
    bool restartRequested() noexcept;

    // Starts bRunner again with the command line it was started with, once everything of
    // the run has gone. Launchers such as Steam follow the process they started, so it
    // stays: on Linux, its image is replaced, keeping its ID; on Windows, which cannot, the
    // process first restarted waits for each next run, which it starts as its child, and
    // a child that restarts only tells it to. Returns the exit status where the process
    // goes on, EXIT_FAILURE where the restart could not start.
    int restart(int argc, char** argv);
}
