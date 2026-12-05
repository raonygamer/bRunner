#pragma once

#include "runtime/ModVersion.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace brunner::runtime
{
    // A runtime installed among the mods: a folder whose mod.json has "is_runtime" true and
    // names, in "executables", its library for this system, which is in the folder.
    struct RuntimePackage
    {
        std::filesystem::path Directory;
        std::filesystem::path Library;
        std::string ID;
        std::string UUID;
        std::string VersionText;
        ModVersion Version;
        // In the mods folder's bundled folder, where bRunner's own copy is.
        bool Bundled = false;
        // The version enabled.json's "versions" asks for.
        bool Pinned = false;

        // The runtimes installed in the mods folder and its bundled folder, in the order to
        // try them: of each runtime, the pinned version, else the newest, an installed copy
        // before the bundled one of the same version; runtimes the user installed before
        // bundled ones; then the other versions, should those fail. Folders that are not
        // runtimes for this system are skipped, and those whose manifest is broken logged.
        static std::vector<RuntimePackage> find(const std::filesystem::path& mods);
    };
}
