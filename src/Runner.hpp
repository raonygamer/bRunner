#pragma once

#include <brunner/RunnerContext.hpp>

namespace brunner
{
    // The process's one runner context: what main builds the game's run from, filled in as
    // each part is made, and what the runtime is handed.
    RunnerContext& runner() noexcept;
}
