#pragma once

#include <functional>
#include <source_location>
#include <string_view>

namespace brunner::tests
{
    void check(bool condition, std::string_view expression, std::source_location location = std::source_location::current());
    int failures() noexcept;

    // Registers a test at static initialization; Main runs them in order.
    struct TestCase
    {
        TestCase(std::string_view name, std::function<void()> body);
    };
}

#define BRUNNER_CHECK(condition) ::brunner::tests::check(static_cast<bool>(condition), #condition)
