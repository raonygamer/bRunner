#pragma once

namespace runner::tests
{
    /// Starts this driver with one suite so its process-wide settings remain isolated.
    ///
    /// @param executable Driver path passed to main.
    /// @param suite Registered suite name.
    /// @return The child status or one if the driver could not start or terminated abnormally.
    int RunIsolated(const char* executable, const char* suite);
}
