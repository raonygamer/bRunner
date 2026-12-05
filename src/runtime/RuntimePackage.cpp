#include "runtime/RuntimePackage.hpp"

#include "Log.hpp"
#include "platform/SharedLibrary.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <ranges>
#include <utility>

namespace brunner::runtime
{
    namespace
    {
        namespace fs = std::filesystem;

        constexpr const char* ManifestFile = "mod.json";
        constexpr const char* EnabledFile = "enabled.json";
        constexpr const char* BundledFolder = "bundled";

        std::optional<nlohmann::json> readJSON(const fs::path& path)
        {
            std::ifstream input(path);
            if (!input)
            {
                return std::nullopt;
            }
            nlohmann::json document = nlohmann::json::parse(input, nullptr, false);
            return document.is_discarded() ? std::nullopt : std::optional(std::move(document));
        }

        // The versions enabled.json pins, by lowercase UUID.
        std::map<std::string, std::string> pinnedVersions(const fs::path& mods)
        {
            std::map<std::string, std::string> pins;
            const std::optional<nlohmann::json> document = readJSON(mods / EnabledFile);
            if (!document || !document->is_object() || !document->contains("versions") || !(*document)["versions"].is_object())
            {
                return pins;
            }
            for (const auto& [uuid, version] : (*document)["versions"].items())
            {
                if (version.is_string())
                {
                    std::string key = uuid;
                    std::ranges::transform(key, key.begin(), [](unsigned char c)
                    {
                        return static_cast<char>(std::tolower(c));
                    });
                    pins.emplace(std::move(key), version.get<std::string>());
                }
            }
            return pins;
        }

        // The package's library for this system, as its manifest's "executables" names it: a
        // file in the package's own folder.
        std::optional<std::string> executable(const nlohmann::json& manifest)
        {
            const auto executables = manifest.find("executables");
            if (executables == manifest.end() || !executables->is_object())
            {
                return std::nullopt;
            }
            const auto file = executables->find(std::string(platform::SharedLibrary::systemName()));
            if (file == executables->end() || !file->is_string())
            {
                return std::nullopt;
            }
            const std::string name = file->get<std::string>();
            if (name.empty() || name == "." || name == ".." || name.find_first_of("/\\:") != std::string::npos)
            {
                return std::nullopt;
            }
            return name;
        }

        // The runtime in folder, if it is one for this system.
        std::optional<RuntimePackage> readPackage(const fs::path& folder, bool bundled, const std::map<std::string, std::string>& pins)
        {
            const std::optional<nlohmann::json> manifest = readJSON(folder / ManifestFile);
            if (!manifest || !manifest->is_object())
            {
                if (fs::exists(folder / ManifestFile))
                {
                    logLine("mods: {} is no JSON object", (folder / ManifestFile).string());
                }
                return std::nullopt;
            }
            const std::optional<std::string> library = manifest->value("is_runtime", false) ? executable(*manifest) : std::nullopt;
            if (!library)
            {
                return std::nullopt;
            }
            RuntimePackage package;
            package.Directory = folder;
            package.Library = folder / *library;
            package.ID = manifest->value("id", "");
            package.UUID = manifest->value("uuid", "");
            package.VersionText = manifest->value("version", "");
            std::ranges::transform(package.UUID, package.UUID.begin(), [](unsigned char c)
            {
                return static_cast<char>(std::tolower(c));
            });
            const std::optional<ModVersion> version = ModVersion::parse(package.VersionText);
            if (package.ID.empty() || package.UUID.empty() || !version)
            {
                logLine("mods: the runtime at {} needs an id, a uuid and a version like 1.0.0", folder.string());
                return std::nullopt;
            }
            if (!fs::is_regular_file(package.Library))
            {
                logLine("mods: the runtime at {} has no {}", folder.string(), package.Library.filename().string());
                return std::nullopt;
            }
            package.Version = *version;
            package.Bundled = bundled;
            const auto pin = pins.find(package.UUID);
            package.Pinned = pin != pins.end() && pin->second == package.VersionText;
            return package;
        }
    }

    std::vector<RuntimePackage> RuntimePackage::find(const fs::path& mods)
    {
        const std::map<std::string, std::string> pins = pinnedVersions(mods);
        const fs::path bundled = mods / BundledFolder;
        std::map<std::pair<std::string, std::string>, std::vector<RuntimePackage>> runtimes;
        for (const fs::path& root : { mods, bundled })
        {
            std::error_code error;
            for (fs::directory_iterator entry(root, error), end; !error && entry != end; entry.increment(error))
            {
                if (entry->path() == bundled || !entry->is_directory())
                {
                    continue;
                }
                if (std::optional<RuntimePackage> package = readPackage(entry->path(), root == bundled, pins))
                {
                    runtimes[{ package->ID, package->UUID }].push_back(std::move(*package));
                }
            }
        }
        std::vector<RuntimePackage> first;
        std::vector<RuntimePackage> rest;
        for (auto& [runtime, versions] : runtimes)
        {
            std::ranges::sort(versions, [](const RuntimePackage& a, const RuntimePackage& b)
            {
                if (a.Pinned != b.Pinned)
                {
                    return a.Pinned;
                }
                if (a.Version != b.Version)
                {
                    return a.Version > b.Version;
                }
                if (a.Bundled != b.Bundled)
                {
                    return !a.Bundled;
                }
                return a.Directory < b.Directory;
            });
            first.push_back(std::move(versions.front()));
            std::ranges::move(versions | std::views::drop(1), std::back_inserter(rest));
        }
        std::ranges::stable_partition(first, [](const RuntimePackage& package)
        {
            return !package.Bundled;
        });
        std::ranges::move(rest, std::back_inserter(first));
        return first;
    }
}
