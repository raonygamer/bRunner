#pragma once

#include <runner/Context.hpp>

namespace runner
{
    /// Accesses the host context shared with the runtime.
    ///
    /// @return The single context for this process. Its service pointers follow each subsystem’s lifetime.
    runner::Context& GetRunner() noexcept;
}
