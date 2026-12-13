#pragma once

#include <filesystem>
#include <utility>
#include <vector>

namespace runner::platform
{
    /// Renames existing directories whose destinations are free, skipping failures.
    ///
    /// @param moves Source and destination path pairs in the order to try them.
    /// @return Destinations of successful moves in the same order.
    std::vector<std::filesystem::path> MoveFolders(const std::vector<std::pair<std::filesystem::path, std::filesystem::path>>& moves);
}
