#pragma once

#include <runner/Export.hpp>
#include <runner/RuntimeModule.hpp>
#include <runner/platform/SharedLibrary.hpp>
#include <runner/runtime/RuntimePackage.hpp>

namespace runner::runtime
{
    /// A selected runtime. Its session is destroyed before the native library is released.
    class RUNNER_API Runtime
    {
    public:
        /// Tries compatible external and bundled candidates in package precedence order.
        ///
        /// @param mods Directory containing installed and bundled runtime packages.
        /// @return First usable runtime or a diagnostic identifying the searched folder.
        static std::expected<Runtime, std::string> Open(const std::filesystem::path& mods);

        /// @return Metadata of the chosen package.
        const RuntimePackage& GetPackage() const noexcept
        {
            return package;
        }

        /// @return Optional command-line help supplied by the runtime.
        std::string GetUsage() const;

        /// @copydoc RuntimeSession::Prepare
        std::expected<bool, std::string> Prepare(Launch& launch);

        /// @copydoc RuntimeSession::Run
        int Run(Context& context);

        /// Transfers ownership of the loaded library and session together.
        Runtime(Runtime&&) noexcept = default;
        Runtime& operator=(Runtime&&) = delete;

    private:
        /// @param selected Installed package metadata.
        /// @param loaded Open native module backing the session.
        /// @param table Borrowed callbacks for the selected module.
        /// @param instance Prepared session that will own the title.
        Runtime(RuntimePackage selected, platform::SharedLibrary loaded, const RuntimeModule& table, std::unique_ptr<RuntimeSession> instance);

        RuntimePackage package;                  ///< Installation chosen during discovery.
        platform::SharedLibrary library;         ///< Owns code throughout session teardown.
        const RuntimeModule& module;             ///< Points into the loaded module.
        std::unique_ptr<RuntimeSession> session; ///< Per-launch state, never shared between candidates.
    };
}
