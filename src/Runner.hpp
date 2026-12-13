#pragma once

#include <runner/Context.hpp>

namespace runner
{
    // The process's one runner context: what main builds the game's run from, filled in as
    // each part is made, and what the runtime is handed.
    runner::Context& GetRunner() noexcept;
}
