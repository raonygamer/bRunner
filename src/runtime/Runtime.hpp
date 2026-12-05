#pragma once

#include <brunner/RuntimeModule.hpp>

#include <optional>

namespace brunner::runtime
{
    // The runtime bRunner started: the first of the mods folder's runtimes, in
    // RuntimePackage's order, that loads, supports this bRunner's RuntimeABIVersion and
    // starts. Its library stays loaded until the process exits, as its hooks and the mods
    // it loaded run from it. The runtime stops when this is destroyed, which must happen
    // once the title has stopped and before the runner's parts go.
    class Runtime
    {
    public:
        // Starts a runtime with the runner, from runner.Options.Mods; none, logged, where no
        // runtime starts. The game then runs without the runtime's fixes and mods.
        static std::optional<Runtime> start(RunnerContext& runner);

        Runtime(Runtime&& other) noexcept;
        Runtime& operator=(Runtime&&) = delete;
        Runtime(const Runtime&) = delete;
        Runtime& operator=(const Runtime&) = delete;
        ~Runtime();

    private:
        explicit Runtime(const RuntimeModule& module) noexcept :
            m_Module(&module)
        {
        }

        const RuntimeModule* m_Module;
    };
}
