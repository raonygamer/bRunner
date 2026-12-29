#pragma once

#include <runner/tests/Suite.hpp>

#include <utility>

namespace runner::tests
{
    /// Registers a case in the runner suite.
    struct TestCase : Suite
    {
        /// @param name Case description.
        /// @param body Checks to run.
        TestCase(std::string_view name, std::function<void()> body) :
            Suite("brunner", name, std::move(body))
        {
        }
    };
}
