#include "Runner.hpp"

namespace brunner
{
    namespace
    {
        RunnerContext s_Runner;
    }

    RunnerContext& runner() noexcept
    {
        return s_Runner;
    }
}
