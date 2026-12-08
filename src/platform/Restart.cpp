#include "platform/Restart.hpp"

#include <atomic>

// Whether a restart was asked for; restarting itself is each system's, in posix/, windows/
// and android/.
namespace runner::platform
{
    namespace
    {
        std::atomic<bool> s_Requested = false;
    }

    void requestRestart() noexcept
    {
        s_Requested.store(true);
    }

    bool restartRequested() noexcept
    {
        return s_Requested.load();
    }
}
