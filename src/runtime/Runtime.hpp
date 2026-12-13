#pragma once

#include <runner/RuntimeModule.hpp>

#include <optional>

namespace runner::runtime
{
    /// The runtime bRunner started: the first of the mods folder's runtimes, in RuntimePackage's order, that
    /// loads, supports this bRunner's RuntimeABIVersion and starts. Its library stays loaded until the process
    /// exits, as its hooks and the mods it loaded run from it. The runtime stops when this is destroyed, which
    /// must happen once the title has stopped and before the runner's parts go.
    class Runtime
    {
    public:
        /// Tries compatible packages until one accepts the runner context.
        ///
        /// @param runner Host services kept alive until after runtime shutdown.
        /// @return Owner of the started runtime or no value to continue without mods.
        static std::optional<Runtime> Start(runner::Context& runner);

        /// Transfers responsibility for calling the stop entry point.
        ///
        /// @param other Runtime left without a module to stop.
        Runtime(Runtime&& other) noexcept;
        /// Prevents replacement of a running module.
        Runtime& operator=(Runtime&&) = delete;
        /// Prevents two owners from stopping the same runtime.
        Runtime(const Runtime&) = delete;
        /// Prevents two owners from stopping the same runtime.
        Runtime& operator=(const Runtime&) = delete;
        /// Stops the module once after all title threads finish.
        ~Runtime();

    private:
        /// Takes responsibility for shutting down a started runtime.
        ///
        /// @param loaded Entry points in the resident library.
        explicit Runtime(const RuntimeModule& loaded) noexcept :
            module(&loaded)
        {
        }

        const RuntimeModule* module; ///< Borrowed entry points, null after transfer.
    };
}
