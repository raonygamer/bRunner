#include "Process.hpp"
#include "Registry.hpp"

#include <runner/tests/Suite.hpp>

#include <algorithm>
#include <cstdio>
#include <exception>
#include <print>
#include <string_view>
#include <vector>

namespace
{
    using runner::tests::Case;

    /// Prints the supported selectors and invocation syntax.
    void Usage()
    {
        std::println("Usage: brunner-tests [--list] [--suite NAME] [--filter TEXT] [-- ARGS...]");
        std::println("With no selectors, run all tests. A bare substring is shorthand for --filter.");
        std::println("Pass -- and arguments to override the asset paths of one matching test.");
    }

    /// @param test Selected case.
    /// @param arguments Executable name followed by explicit arguments, without a terminator.
    /// @return Whether the entry point succeeded without failing a check.
    bool Run(const Case& test, std::vector<char*>& arguments)
    {
        std::string path;
        const auto count = arguments.size();
        if (count == 1 && !test.Argument.empty())
        {
            path = test.Argument;
            arguments.push_back(path.data());
        }
        arguments.push_back(nullptr);
        const int before = runner::tests::GetFailures();
        int result = 1;
        try
        {
            result = test.Run(static_cast<int>(arguments.size() - 1), arguments.data());
        }
        catch (const runner::tests::Failure&)
        {
            // The case has already identified the failed assertion.
        }
        catch (const std::exception& error)
        {
            std::println(stderr, "{}: {}", test.Group, error.what());
        }
        arguments.resize(count);
        if (result != 0)
            std::println(stderr, "{} returned {}", test.Group, result);
        return result == 0 && runner::tests::GetFailures() == before;
    }
}

int main(int argc, char** argv)
{
    bool list = false;
    std::string_view group;
    std::string_view filter;
    std::vector<char*> arguments{ argv[0] };
    for (int index = 1; index < argc; ++index)
    {
        const std::string_view option = argv[index];
        if (option == "--help" || option == "-h")
        {
            Usage();
            return 0;
        }
        if (option == "--list" || option == "-l")
            list = true;
        else if (option == "--")
        {
            arguments.insert(arguments.end(), argv + index + 1, argv + argc);
            break;
        }
        else if (option == "--suite" && group.empty() && index + 1 < argc && argv[index + 1][0])
            group = argv[++index];
        else if (option == "--filter" && filter.empty() && index + 1 < argc && argv[index + 1][0])
            filter = argv[++index];
        else if (!option.empty() && !option.starts_with('-') && filter.empty())
            filter = option;
        else
        {
            std::println(stderr, "Invalid option or missing value for '{}'", option);
            Usage();
            return 2;
        }
    }

    std::vector<const Case*> selected;
    for (const auto& test : runner::tests::GetRegistry())
    {
        if ((group.empty() || group == test.Group) && (test.Group.contains(filter) || test.Name.contains(filter)))
            selected.push_back(&test);
    }
    if (selected.empty())
    {
        std::println(stderr, "No matching tests. Use --list to see available tests.");
        return 2;
    }
    if (arguments.size() > 1 && (selected.size() != 1 || !selected.front()->Arguments || list))
    {
        std::println(stderr, "Arguments require one selected test that accepts them.");
        return 2;
    }

    std::ranges::stable_sort(selected, {}, &Case::Group);
    std::size_t failures = 0;
    for (const auto* test : selected)
    {
        const auto name = test->Name.empty() ? test->Group : test->Group + " / " + test->Name;
        if (list)
        {
            std::println("{}", name);
            continue;
        }
        const bool child = selected.size() > 1 && test->Mode == runner::tests::Isolation::Process;
        if (child)
            std::fflush(stdout);
        const bool passed = child ? runner::tests::RunIsolated(argv[0], test->Group.c_str()) == 0 : Run(*test, arguments);
        std::println("{} {}", passed ? "pass" : "FAIL", name);
        failures += !passed;
    }
    if (!list)
        std::println("{} passed, {} failed", selected.size() - failures, failures);
    return failures ? 1 : 0;
}
