#include "Check.hpp"

#include <cstdio>
#include <print>
#include <string>
#include <vector>

namespace brunner::tests
{
    namespace
    {
        struct Registered
        {
            std::string Name;
            std::function<void()> Body;
        };

        std::vector<Registered>& registry()
        {
            static std::vector<Registered> s_Registry;
            return s_Registry;
        }

        int s_Failures = 0;
    }

    int failures() noexcept
    {
        return s_Failures;
    }

    void check(bool condition, std::string_view expression, std::source_location location)
    {
        if (!condition)
        {
            s_Failures++;
            std::println(stderr, "{}:{}: check failed: {}", location.file_name(), location.line(), expression);
        }
    }

    TestCase::TestCase(std::string_view name, std::function<void()> body)
    {
        registry().push_back({ std::string(name), std::move(body) });
    }
}

int main()
{
    for (const auto& test : brunner::tests::registry())
    {
        const int before = brunner::tests::failures();
        test.Body();
        std::println("{} {}", brunner::tests::failures() == before ? "pass" : "FAIL", test.Name);
    }
    return brunner::tests::failures() == 0 ? 0 : 1;
}
