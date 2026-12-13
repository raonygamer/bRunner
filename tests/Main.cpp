#include "Check.hpp"

#include <cstdio>
#include <print>
#include <string>
#include <vector>

namespace runner::tests
{
    namespace
    {
        struct Registered
        {
            std::string Name;
            std::function<void()> Body;
        };

        std::vector<Registered>& GetRegistry()
        {
            static std::vector<Registered> Registry;
            return Registry;
        }

        int Failures = 0;
    }

    int GetFailures() noexcept
    {
        return Failures;
    }

    void Check(bool condition, std::string_view expression, std::source_location location)
    {
        if (!condition)
        {
            Failures++;
            std::println(stderr, "{}:{}: check failed: {}", location.file_name(), location.line(), expression);
        }
    }

    TestCase::TestCase(std::string_view name, std::function<void()> body)
    {
        GetRegistry().push_back({ std::string(name), std::move(body) });
    }
}

int main()
{
    for (const auto& test : runner::tests::GetRegistry())
    {
        const int before = runner::tests::GetFailures();
        test.Body();
        std::println("{} {}", runner::tests::GetFailures() == before ? "pass" : "FAIL", test.Name);
    }
    return runner::tests::GetFailures() == 0 ? 0 : 1;
}
