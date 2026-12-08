#pragma once

#include <filesystem>
#include <utility>
#include <vector>

namespace runner::platform
{
    // Renames each folder that exists to its new name where that is free; the folders moved.
    std::vector<std::filesystem::path> moveFolders(const std::vector<std::pair<std::filesystem::path, std::filesystem::path>>& moves);
}
