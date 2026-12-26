#pragma once

namespace runner::platform
{
    /// Drops staged modules once the guest machine has disposed of the last hook callback.
    void ReleasePackages();
}
