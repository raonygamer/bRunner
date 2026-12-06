#include "runtime/Runtime.hpp"

#include "Log.hpp"
#include "platform/SharedLibrary.hpp"
#include "runtime/RuntimePackage.hpp"

#include <utility>

namespace runner::runtime
{
    std::optional<Runtime> Runtime::start(runner::Context& runner)
    {
        for (const RuntimePackage& package : RuntimePackage::find(runner.Options.Mods))
        {
            auto library = platform::SharedLibrary::open(package.Library);
            if (!library)
            {
                logLine("mods: runtime {} {} load failed: {}", package.ID, package.VersionText, library.error());
                continue;
            }
            const auto query = library->function<QueryRuntime>(QueryRuntimeSymbol);
            const RuntimeModule* module = query ? query(RuntimeABIVersion) : nullptr;
            if (!module || !module->compatible())
            {
                logLine("mods: runtime {} {} incompatible with this bRunner", package.ID, package.VersionText);
                continue;
            }
            // From Start on, its hooks and the mods it loads may run from the library.
            library->keep();
            if (!module->Start(runner, runner.Options.Mods, package.Directory))
            {
                logLine("mods: runtime {} {} start failed", package.ID, package.VersionText);
                continue;
            }
            logLine("mods: runtime {} {}{}", package.ID, package.VersionText, package.Bundled ? " (bundled)" : "");
            return Runtime(*module);
        }
        logLine("mods: no runtime in {}; running without fixes and mods", runner.Options.Mods.string());
        return std::nullopt;
    }

    Runtime::Runtime(Runtime&& other) noexcept :
        m_Module(std::exchange(other.m_Module, nullptr))
    {
    }

    Runtime::~Runtime()
    {
        if (m_Module)
        {
            m_Module->Stop();
        }
    }
}
