#include <runner/platform/Paths.hpp>

#include "platform/PathMoves.hpp"

#include <cstdlib>

namespace runner::platform
{
    std::vector<std::filesystem::path> AdoptBlackoutData()
    {
        std::vector<std::pair<std::filesystem::path, std::filesystem::path>> moves;
        // The hard disk's folder, and SDL's preferences folder, which holds the caches.
        if (const char* localAppData = std::getenv("LOCALAPPDATA"))
        {
            moves.emplace_back(std::filesystem::path(localAppData) / "Blackout", std::filesystem::path(localAppData) / "bRunner");
        }
        if (const char* appData = std::getenv("APPDATA"))
        {
            moves.emplace_back(std::filesystem::path(appData) / "blackout", std::filesystem::path(appData) / "brunner");
        }
        return MoveFolders(moves);
    }

    std::filesystem::path GetPerfMapPath()
    {
        return {};
    }
}
