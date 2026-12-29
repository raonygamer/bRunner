#include <runner/runtime/Runtime.hpp>

#include <runner/Log.hpp>

#include <exception>
#include <format>
#include <utility>

namespace runner::runtime
{
    Runtime::Runtime(RuntimePackage selected, platform::SharedLibrary loaded, const RuntimeModule& table, std::unique_ptr<RuntimeSession> instance) :
        package(std::move(selected)),
        library(std::move(loaded)),
        module(table),
        session(std::move(instance))
    {
    }

    std::expected<Runtime, std::string> Runtime::Open(const std::filesystem::path& mods)
    {
        for (auto& candidate : RuntimePackage::Find(mods))
        {
            auto loaded = platform::SharedLibrary::OpenPackage(candidate.Library);
            if (!loaded)
            {
                LogLine("mods: runtime {} {} load failed: {}", candidate.ID, candidate.VersionText, loaded.error());
                continue;
            }
            try
            {
                const auto query = loaded->FindFunction<QueryRuntime>(QueryRuntimeSymbol);
                const RuntimeModule* table = query ? query(RuntimeABIVersion) : nullptr;
                if (!table || !table->IsCompatible())
                {
                    LogLine("mods: runtime {} {} requires a different runner ABI", candidate.ID, candidate.VersionText);
                    continue;
                }
                auto instance = table->Create(candidate.Directory);
                if (!instance || !*instance)
                {
                    LogLine("mods: runtime {} {} rejected: {}", candidate.ID, candidate.VersionText, instance ? "no session" : instance.error());
                    continue;
                }
                return Runtime(std::move(candidate), std::move(*loaded), *table, std::move(*instance));
            }
            catch (const std::exception& error)
            {
                LogLine("mods: runtime {} {} rejected: {}", candidate.ID, candidate.VersionText, error.what());
            }
        }
        return std::unexpected(std::format("No compatible runtime in {} or its bundled folder. Install a runtime mod for {} (runtime ABI {}, context {}).", mods.string(), platform::SharedLibrary::GetSystemName(), RuntimeABIVersion, Context::CurrentVersion));
    }

    std::string Runtime::GetUsage() const
    {
        return module.GetUsage ? module.GetUsage() : std::string{};
    }

    std::expected<bool, std::string> Runtime::Prepare(Launch& launch)
    {
        return session->Prepare(launch);
    }

    int Runtime::Run(Context& context)
    {
        // Guest hooks and callbacks from loaded mods can still be referenced during
        // kernel and machine teardown. Keep only the runtime that actually ran.
        library.Keep();
        return session->Run(context);
    }
}
