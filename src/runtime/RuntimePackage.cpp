#include "runtime/RuntimePackage.hpp"

#include "Log.hpp"
#include "platform/SharedLibrary.hpp"
#include <runner/ModLibrary.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <ranges>
#include <utility>

namespace runner::runtime
{
    namespace
    {
        namespace fs = std::filesystem;

        constexpr const char* ManifestFile = "mod.json";    ///< Metadata read at the root of each candidate package.
        constexpr const char* EnabledFile = "enabled.json"; ///< User selections shared with the mod loader.
        constexpr const char* BundledFolder = "bundled";    ///< Name reserved for copies distributed with the runner.

        /// Reads package metadata without throwing for a parse error.
        ///
        /// @param path Manifest or selection file.
        /// @return Parsed document or no value for an inaccessible or invalid file.
        std::optional<nlohmann::json> ReadJSON(const fs::path& path)
        {
            std::ifstream input(path);
            if (!input)
            {
                return std::nullopt;
            }
            nlohmann::json document = nlohmann::json::parse(input, nullptr, false);
            return document.is_discarded() ? std::nullopt : std::optional(std::move(document));
        }

        /// Reads explicit selections before ordering packages.
        ///
        /// @param mods Directory containing the selection file.
        /// @return Version strings by lowercase UUID, empty without valid selections.
        std::map<std::string, std::string> PinnedVersions(const fs::path& mods)
        {
            std::map<std::string, std::string> pins;
            const std::optional<nlohmann::json> document = ReadJSON(mods / EnabledFile);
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

        /// Selects a library for this platform.
        ///
        /// @param manifest Package metadata.
        /// @return A local filename or no value when missing or outside the package.
        std::optional<std::string> Executable(const nlohmann::json& manifest)
        {
            const auto executables = manifest.find("executables");
            if (executables == manifest.end() || !executables->is_object())
            {
                return std::nullopt;
            }
            const auto system = platform::SharedLibrary::GetSystemName();
            auto file = executables->find(std::string(system));
            if ((system == "android" || system == "linux-aarch64") && file == executables->end())
            {
                file = executables->find("linux"); // Legacy Android builds used a flat Linux entry.
            }
            if (file == executables->end() || !file->is_string())
            {
                return std::nullopt;
            }
            const std::string name = file->get<std::string>();
            if (!runner::IsModLibrary(system, name))
            {
                return std::nullopt;
            }
            return name;
        }

        /// Checks a candidate and collects the fields used to rank it.
        ///
        /// @param folder Candidate installation directory.
        /// @param bundled Whether it came from the distribution.
        /// @param pins Version requests indexed by lowercase UUID.
        /// @return Usable runtime or no value for a skipped package.
        std::optional<RuntimePackage> ReadPackage(const fs::path& folder, bool bundled, const std::map<std::string, std::string>& pins)
        {
            const std::optional<nlohmann::json> manifest = ReadJSON(folder / ManifestFile);
            if (!manifest || !manifest->is_object())
            {
                if (fs::exists(folder / ManifestFile))
                {
                    LogLine("mods: {}: not a JSON object", (folder / ManifestFile).string());
                }
                return std::nullopt;
            }
            const std::optional<std::string> library = manifest->value("is_runtime", false) ? Executable(*manifest) : std::nullopt;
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
            const std::optional<ModVersion> version = ModVersion::Parse(package.VersionText);
            if (package.ID.empty() || package.UUID.empty() || !version)
            {
                LogLine("mods: runtime at {}: id, uuid or version (1.0.0) missing", folder.string());
                return std::nullopt;
            }
            if (!fs::is_regular_file(package.Library))
            {
                LogLine("mods: runtime at {}: {} missing", folder.string(), package.Library.filename().string());
                return std::nullopt;
            }
            package.Version = *version;
            package.Bundled = bundled;
            const auto pin = pins.find(package.UUID);
            package.Pinned = pin != pins.end() && pin->second == package.VersionText;
            return package;
        }
    }

    std::vector<RuntimePackage> RuntimePackage::Find(const fs::path& mods)
    {
        const std::map<std::string, std::string> pins = PinnedVersions(mods);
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
                if (std::optional<RuntimePackage> package = ReadPackage(entry->path(), root == bundled, pins))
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
