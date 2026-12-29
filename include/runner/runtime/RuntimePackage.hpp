#pragma once

#include <runner/Export.hpp>
#include <runner/package/Path.hpp>
#include <runner/runtime/ModVersion.hpp>

#include <filesystem>
#include <string>
#include <vector>

namespace runner::runtime
{
    /// A runtime installed among the mods: a directory or archive whose mod.json has "is_runtime" true and names, in
    /// "executables", its library for this system, which is in the folder.
    struct RUNNER_API RuntimePackage
    {
        package::Path Directory; ///< Package root passed to the runtime at startup.
        package::Path Library;   ///< Path to the selected platform entry point library.
        std::string ID;          ///< Human-readable package identifier used in diagnostics.
        std::string UUID;        ///< Lowercase identity matching installed copies.
        std::string VersionText; ///< Exact manifest spelling used for diagnostics.
        ModVersion Version;      ///< Parsed precedence for candidate ordering.
        /// In the mods folder's bundled folder, where bRunner's own copy is.
        bool Bundled = false;

        /// Tries the newest version of each runtime first, preferring external copies on ties.
        /// External runtimes precede bundled runtimes. Older versions remain available for fallback.
        /// Folders that are not runtimes for this system are skipped, and those whose manifest is broken logged.
        ///
        /// @param mods Root containing installed mods and the bundled directory.
        /// @return Usable candidates in startup order, possibly empty.
        static std::vector<RuntimePackage> Find(const std::filesystem::path& mods);
    };
}
