#include "Runner.hpp"

namespace runner
{
    namespace
    {
        runner::Context Runner;
    }

    runner::Context& GetRunner() noexcept
    {
        return Runner;
    }
}
