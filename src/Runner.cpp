#include "Runner.hpp"

namespace runner
{
    namespace
    {
        runner::Context s_Runner;
    }

    runner::Context& runner() noexcept
    {
        return s_Runner;
    }
}
