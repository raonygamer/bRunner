#pragma once

#include <functional>
#include <source_location>
#include <string_view>

/// Registration API for native tests linked into brunner-tests.
namespace runner::tests
{
    /// Stops the current case after it has printed a diagnostic. Other cases can still run.
    struct Failure
    {
    };

    /// Reports a failure without interrupting the remaining checks in a case.
    ///
    /// @param condition Required result.
    /// @param expression Source expression printed on failure.
    /// @param location Call site of the check.
    void Check(bool condition, std::string_view expression, std::source_location location = std::source_location::current());

    /// Suites changing process-wide state must run alone.
    enum class Isolation
    {
        None,
        Process
    };

    /// Registers one case during static initialization. Names are shared with CTest.
    struct Suite
    {
        /// @param group Name of the suite containing this case.
        /// @param name Description shown by --list and used for filtering.
        /// @param body Case that reports failures through Check.
        Suite(std::string_view group, std::string_view name, std::function<void()> body);

        /// @param name Unique suite name.
        /// @param run Entry point returning zero for success.
        Suite(std::string_view name, int (*run)());

        /// @param name Unique suite name.
        /// @param run Entry point receiving the executable name and arguments after --.
        /// @param argument Default data path when the caller supplies no arguments.
        /// @param isolation Whether to start a fresh driver when running multiple suites.
        Suite(std::string_view name, int (*run)(int, char**), std::string_view argument = {}, Isolation isolation = Isolation::None);
    };
}

#define RUNNER_CHECK(condition) ::runner::tests::Check(static_cast<bool>(condition), #condition)
