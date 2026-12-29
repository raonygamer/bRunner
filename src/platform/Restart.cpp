#include <runner/platform/Restart.hpp>

#include <atomic>

// Whether a restart was asked for; restarting itself is each system's, in posix/, windows/
// and android/.
namespace runner::platform
{
    namespace
    {
        std::atomic<bool> Requested = false; ///< Whether any thread has asked for another run at shutdown.
    }

    void RequestRestart() noexcept
    {
        Requested.store(true);
    }

    bool IsRestartRequested() noexcept
    {
        return Requested.load();
    }
}
