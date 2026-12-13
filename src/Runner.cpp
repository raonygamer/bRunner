#include "Runner.hpp"

namespace runner
{
    namespace
    {
        runner::Context Runner; ///< Process-wide service references populated as each subsystem starts.
    }

    runner::Context& GetRunner() noexcept
    {
        return Runner;
    }
}
