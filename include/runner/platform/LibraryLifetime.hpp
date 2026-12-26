#pragma once

#include <runner/Export.hpp>

namespace runner::platform
{
    /// Drops staged modules once the guest machine has disposed of the last hook callback.
    RUNNER_API void ReleasePackages();
}
