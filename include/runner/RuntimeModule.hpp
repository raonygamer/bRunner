#pragma once

#include <runner/Context.hpp>
#include <runner/package/Path.hpp>

#include <cstdint>
#include <expected>
#include <memory>
#include <string>

namespace runner
{
    /// Version of the query table and session interface.
    inline constexpr std::uint32_t RuntimeABIVersion = 3;

    /// One launch of a runtime mod. Constructed and destroyed by the runtime library.
    class RuntimeSession
    {
    public:
        virtual ~RuntimeSession() = default;

        /// Validates private arguments and selects the title before any guest memory is allocated.
        ///
        /// @param launch Paths, build details and options for this invocation.
        /// @return True to load the title, false for a user cancellation, or a diagnostic.
        virtual std::expected<bool, std::string> Prepare(Launch& launch) = 0;

        /// Owns execution, including services, callbacks, guest threads and their teardown.
        ///
        /// @param context Borrowed services. No reference to these may survive this call.
        /// @return Process exit status after all title threads have stopped.
        virtual int Run(Context& context) = 0;
    };

    /// Immutable callback table returned by a runtime mod.
    struct RuntimeModule
    {
        std::uint32_t Version;        ///< RuntimeABIVersion supported by this library.
        std::uint32_t Size;           ///< Byte size of this table.
        std::uint32_t ContextVersion; ///< Required runner::Context layout.

        /// @return Usage text for this runtime's own command-line options.
        std::string (*GetUsage)();

        /// Verifies the package before claiming a session. Failed candidates can be unloaded.
        ///
        /// @param directory Borrowed path to the candidate's package root.
        /// @return New session or a reason to try another installed version.
        std::expected<std::unique_ptr<RuntimeSession>, std::string> (*Create)(const package::Path& directory);

        /// @return Whether the loader can call every required entry point safely.
        bool IsCompatible() const noexcept
        {
            return Version == RuntimeABIVersion && Size >= sizeof(RuntimeModule) && ContextVersion == Context::CurrentVersion && Create;
        }
    };

    /// Entry point exported with C linkage by a runtime shared library.
    using QueryRuntime = const RuntimeModule* (*)(std::uint32_t version);
    /// Exact public name resolved by the native loader.
    inline constexpr const char* QueryRuntimeSymbol = "RunnerQueryRuntime";
}
