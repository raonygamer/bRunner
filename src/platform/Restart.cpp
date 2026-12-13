#include "platform/Restart.hpp"

#include <atomic>

// Whether a restart was asked for; restarting itself is each system's, in posix/, windows/
// and android/.
namespace runner::platform
{
    namespace
    {
        std::atomic<bool> Requested = false;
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
