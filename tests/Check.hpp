#pragma once

#include <functional>
#include <source_location>
#include <string_view>

namespace runner::tests
{
    void Check(bool condition, std::string_view expression, std::source_location location = std::source_location::current());
    int GetFailures() noexcept;

    // Registers a test at static initialization; Main runs them in order.
    struct TestCase
    {
        TestCase(std::string_view name, std::function<void()> body);
    };
}

#define RUNNER_CHECK(condition) ::runner::tests::Check(static_cast<bool>(condition), #condition)
