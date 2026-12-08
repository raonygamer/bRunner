#include <runner/platform/Paths.hpp>

#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_stdinc.h>

#include <cstdlib>
#include <format>
#include <system_error>
#include <utility>

#ifdef __linux__
#include <unistd.h>
#endif

namespace runner::platform
{
    std::filesystem::path executableDirectory()
    {
        // SDL keeps the string; it needs no initialization.
        if (const char* base = SDL_GetBasePath())
        {
            return std::filesystem::path(reinterpret_cast<const char8_t*>(base));
        }
        return std::filesystem::current_path();
    }

    std::vector<std::filesystem::path> adoptBlackoutData()
    {
        std::vector<std::pair<std::filesystem::path, std::filesystem::path>> moves;
#ifdef _WIN32
        // The hard disk's folder, and SDL's preferences folder, which holds the caches.
        if (const char* localAppData = std::getenv("LOCALAPPDATA"))
        {
            moves.emplace_back(std::filesystem::path(localAppData) / "Blackout", std::filesystem::path(localAppData) / "bRunner");
        }
        if (const char* appData = std::getenv("APPDATA"))
        {
            moves.emplace_back(std::filesystem::path(appData) / "blackout", std::filesystem::path(appData) / "brunner");
        }
#else
        // Both in the one folder.
        std::filesystem::path dataHome;
        if (const char* xdg = std::getenv("XDG_DATA_HOME"); xdg && *xdg)
        {
            dataHome = xdg;
        }
        else if (const char* home = std::getenv("HOME"))
        {
            dataHome = std::filesystem::path(home) / ".local" / "share";
        }
        if (!dataHome.empty())
        {
            moves.emplace_back(dataHome / "blackout", dataHome / "brunner");
        }
#endif
        std::vector<std::filesystem::path> moved;
        for (const auto& [from, to] : moves)
        {
            std::error_code error;
            if (std::filesystem::is_directory(from, error) && !std::filesystem::exists(to, error))
            {
                std::filesystem::rename(from, to, error);
                if (!error)
                {
                    moved.push_back(to);
                }
            }
        }
        return moved;
    }

    std::filesystem::path cacheDirectory()
    {
        std::filesystem::path base;
        if (char* preferences = SDL_GetPrefPath("", "brunner"))
        {
            base = std::filesystem::path(reinterpret_cast<const char8_t*>(preferences));
            SDL_free(preferences);
        }
        else
        {
            base = executableDirectory();
        }
        const std::filesystem::path cache = base / "cache";
        std::error_code error;
        std::filesystem::create_directories(cache, error);
        return error ? std::filesystem::path() : cache;
    }

    std::filesystem::path perfMapPath()
    {
#if defined(__ANDROID__)
        // The app's own cache folder, which run-as reads: an app has no /tmp.
        const std::filesystem::path cache = cacheDirectory();
        return cache.empty() ? std::filesystem::path() : cache / std::format("perf-{}.map", getpid());
#elif defined(__linux__)
        return std::format("/tmp/perf-{}.map", getpid());
#else
        return {};
#endif
    }
}
