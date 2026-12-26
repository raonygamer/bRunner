#include <runner/tests/Suite.hpp>

#include "Registry.hpp"

#include <cstdio>
#include <print>
#include <utility>

namespace runner::tests
{
    namespace
    {
        int Failures = 0; ///< Failed checks across all cases in this process.
    }

    std::vector<Case>& GetRegistry()
    {
        static std::vector<Case> Registry;
        return Registry;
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

    Suite::Suite(std::string_view group, std::string_view name, std::function<void()> body)
    {
        GetRegistry().push_back({ std::string(group), std::string(name), [test = std::move(body)](int, char**)
        {
            test();
            return 0;
        },
                                  false,
                                  {} });
    }

    Suite::Suite(std::string_view name, int (*run)())
    {
        GetRegistry().push_back({ std::string(name), {}, [run](int, char**)
        {
            return run();
        },
                                  false,
                                  {} });
    }

    Suite::Suite(std::string_view name, int (*run)(int, char**), std::string_view argument, Isolation isolation)
    {
        GetRegistry().push_back({ std::string(name), {}, run, true, std::string(argument), isolation });
    }
}
