#include <runner/runtime/RuntimePackage.hpp>

#include <runner/Log.hpp>
#include <runner/ModLibrary.hpp>
#include <runner/package/Input.hpp>
#include <runner/platform/SharedLibrary.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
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

        constexpr const char* ManifestFile = "mod.json"; ///< Metadata read at the root of each candidate package.
        constexpr const char* BundledFolder = "bundled"; ///< Name reserved for copies distributed with the runner.

        /// Reads package metadata without throwing for a parse error.
        ///
        /// @param path Manifest file.
        /// @return Parsed document or no value for an inaccessible or invalid file.
        std::optional<nlohmann::json> ReadJSON(const package::Path& path)
        {
            if (path.GetSize() > 1024 * 1024)
                return std::nullopt;
            package::Input input(path);
            if (!input)
            {
                return std::nullopt;
            }
            nlohmann::json document = nlohmann::json::parse(input, nullptr, false);
            return document.is_discarded() ? std::nullopt : std::optional(std::move(document));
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
        /// @return Usable runtime or no value for a skipped package.
        std::optional<RuntimePackage> ReadPackage(const package::Path& folder, bool bundled)
        {
            const std::optional<nlohmann::json> manifest = ReadJSON(folder / ManifestFile);
            if (!manifest || !manifest->is_object())
            {
                if ((folder / ManifestFile).IsFile())
                {
                    LogLine("mods: {}: not a JSON object", (folder / ManifestFile).Describe());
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
                LogLine("mods: runtime at {}: id, uuid or version (1.0.0) missing", folder.Describe());
                return std::nullopt;
            }
            if (!package.Library.IsFile())
            {
                LogLine("mods: runtime at {}: {} missing", folder.Describe(), package.Library.GetName().string());
                return std::nullopt;
            }
            package.Version = *version;
            package.Bundled = bundled;
            return package;
        }
    }

    std::vector<RuntimePackage> RuntimePackage::Find(const fs::path& mods)
    {
        const fs::path bundled = mods / BundledFolder;
        std::map<std::pair<std::string, std::string>, std::vector<RuntimePackage>> runtimes;
        for (const fs::path& root : { mods, bundled })
        {
            for (const auto& folder : package::Discover(root))
            {
                try
                {
                    if (auto candidate = ReadPackage(folder, root == bundled))
                        runtimes[{ candidate->ID, candidate->UUID }].push_back(std::move(*candidate));
                }
                catch (const std::exception& invalid)
                {
                    LogLine("mods: {}: invalid manifest: {}", folder.Describe(), invalid.what());
                }
            }
        }
        std::vector<RuntimePackage> first;
        std::vector<RuntimePackage> rest;
        for (auto& [runtime, versions] : runtimes)
        {
            std::ranges::sort(versions, [](const RuntimePackage& a, const RuntimePackage& b)
            {
                if (a.Version != b.Version)
                {
                    return a.Version > b.Version;
                }
                if (a.Bundled != b.Bundled)
                {
                    return !a.Bundled;
                }
                return a.Directory.Describe() < b.Directory.Describe();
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
