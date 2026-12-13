#pragma once

#include <runner/Context.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>

namespace runner
{
    inline constexpr std::uint32_t RuntimeABIVersion = 1; ///< Version passed to the runtime's query entry point.

    /// Functions a runtime supplies before any title thread starts.
    ///
    /// The selected package declares `is_runtime` and a library for this host in `executables`.
    /// bRunner queries that library through RunnerQueryRuntime. The runtime loads the remaining mods.
    struct RuntimeModule
    {
        std::uint32_t Version; ///< ABI implemented by this library.
        std::uint32_t Size;    ///< Bytes available in the returned table, including this header.
        /// Called once, before the title runs, with the context bRunner keeps until it exits. modsDirectory is
        /// where mods are installed; ownDirectory is the runtime's package. Returns whether the runtime started.
        bool (*Start)(runner::Context& runner, const std::filesystem::path& modsDirectory, const std::filesystem::path& ownDirectory);
        /// Called once the title has stopped, before bRunner takes its parts down.
        void (*Stop)();

        /// Checks the table before calling into the runtime.
        ///
        /// @return True for a matching version, a complete table and both entry points.
        bool IsCompatible() const noexcept
        {
            return Version == RuntimeABIVersion && Size >= sizeof(RuntimeModule) && Start && Stop;
        }
    };

    /// RunnerQueryRuntime: the runtime for version, or none where it supports no such version.
    using QueryRuntime = const RuntimeModule* (*)(std::uint32_t version);

    /// Export the loader resolves in the selected library.
    inline constexpr const char* QueryRuntimeSymbol = "RunnerQueryRuntime";
}
