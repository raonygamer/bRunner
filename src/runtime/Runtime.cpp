#include "runtime/Runtime.hpp"

#include <runner/Log.hpp>
#include <runner/platform/SharedLibrary.hpp>
#include <runner/runtime/RuntimePackage.hpp>

#include <utility>

namespace runner::runtime
{
    std::optional<Runtime> Runtime::Start(runner::Context& runner)
    {
        for (const RuntimePackage& package : RuntimePackage::Find(runner.Options.Mods))
        {
            auto library = platform::SharedLibrary::Open(package.Library);
            if (!library)
            {
                LogLine("mods: runtime {} {} load failed: {}", package.ID, package.VersionText, library.error());
                continue;
            }
            const auto query = library->FindFunction<QueryRuntime>(QueryRuntimeSymbol);
            const RuntimeModule* module = query ? query(RuntimeABIVersion) : nullptr;
            if (!module || !module->IsCompatible())
            {
                LogLine("mods: runtime {} {} incompatible with this bRunner", package.ID, package.VersionText);
                continue;
            }
            // From Start on, its hooks and the mods it loads may run from the library.
            library->Keep();
            if (!module->Start(runner, runner.Options.Mods, package.Directory))
            {
                LogLine("mods: runtime {} {} start failed", package.ID, package.VersionText);
                continue;
            }
            LogLine("mods: runtime {} {}{}", package.ID, package.VersionText, package.Bundled ? " (bundled)" : "");
            return Runtime(*module);
        }
        LogLine("mods: no runtime in {}; running without fixes and mods", runner.Options.Mods.string());
        return std::nullopt;
    }

    Runtime::Runtime(Runtime&& other) noexcept :
        module(std::exchange(other.module, nullptr))
    {
    }

    Runtime::~Runtime()
    {
        if (module)
        {
            module->Stop();
        }
    }
}
