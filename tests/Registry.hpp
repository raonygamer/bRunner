#pragma once

#include <runner/tests/Suite.hpp>

#include <functional>
#include <string>
#include <vector>

namespace runner::tests
{
    /// One callable test with its selection and argument metadata.
    struct Case
    {
        std::string Group;                   ///< CTest suite.
        std::string Name;                    ///< Description, empty for a standalone suite.
        std::function<int(int, char**)> Run; ///< Returns zero on success.
        bool Arguments = false;              ///< Accepts arguments after --.
        std::string Argument;                ///< Optional default asset path.
        Isolation Mode = Isolation::None;    ///< Process boundary required by this suite.
    };

    /// @return Cases registered before main, in registration order.
    std::vector<Case>& GetRegistry();

    /// @return Failed checks reported since process startup.
    int GetFailures() noexcept;
}
