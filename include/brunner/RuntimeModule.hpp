#pragma once

#include <brunner/RunnerContext.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>

// The runtime: the one mod that bRunner loads itself, from the mods folder, and that loads
// the others. Its package holds mod.json, with "is_runtime" true and the systems it runs on
// in "os", and the library: mod.so on Linux, mod.dll on Windows. The library exports
// BlackoutQueryRuntime, which bRunner calls with the version it was built for.
namespace brunner
{
    inline constexpr std::uint32_t RuntimeABIVersion = 1;

    struct RuntimeModule
    {
        std::uint32_t Version;
        std::uint32_t Size;
        // Called once, before the title runs, with the context bRunner keeps until it
        // exits. modsDirectory is where mods are installed; ownDirectory is the runtime's
        // package. Returns whether the runtime started.
        bool (*Start)(RunnerContext& runner, const std::filesystem::path& modsDirectory, const std::filesystem::path& ownDirectory);
        // Called once the title has stopped, before bRunner takes its parts down.
        void (*Stop)();

        bool compatible() const noexcept
        {
            return Version == RuntimeABIVersion && Size >= sizeof(RuntimeModule) && Start && Stop;
        }
    };

    // BlackoutQueryRuntime: the runtime for version, or none where it supports no such
    // version.
    using QueryRuntime = const RuntimeModule* (*)(std::uint32_t version);

    inline constexpr const char* QueryRuntimeSymbol = "BlackoutQueryRuntime";
}
