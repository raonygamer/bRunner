#include "platform/GamePicker.hpp"

#include "Log.hpp"
#include "game/GameDisc.hpp"
#include "platform/SDLSession.hpp"
#include <runner/platform/Paths.hpp>

#include <SDL3/SDL.h>

#include <chrono>
#include <fstream>
#include <future>
#include <iterator>
#include <string>

namespace runner::platform
{
    bool PickGame(std::filesystem::path& game)
    {
        std::error_code error;
        if (std::filesystem::is_regular_file(game, error) || std::filesystem::is_regular_file(game / "default.xbe", error))
            return true;

        const auto cache = GetCacheDirectory();
        const auto saved = cache / "game.path";
        if (!cache.empty())
        {
            std::ifstream file(saved, std::ios::binary);
            const std::string bytes(std::istreambuf_iterator<char>{ file }, {});
            if (!bytes.empty())
            {
                const std::filesystem::path previous(reinterpret_cast<const char8_t*>(bytes.c_str()));
                if (game::GameDisc::IsSupportedImage(previous))
                {
                    game = previous;
                    return true;
                }
            }
        }

        if (!SDL_InitSubSystem(SDL_INIT_VIDEO))
        {
            LogLine("Cannot open the disc chooser: {}", SDL_GetError());
            return false;
        }
        bool selected = false;
        SDL_DialogFileFilter filter{ "BLACK Xbox disc image", "iso;xiso" };
        const SDL_PropertiesID properties = SDL_CreateProperties();
        SDL_SetStringProperty(properties, SDL_PROP_FILE_DIALOG_TITLE_STRING, "Choose BLACK for Xbox (USA or Europe)");
        SDL_SetPointerProperty(properties, SDL_PROP_FILE_DIALOG_FILTERS_POINTER, &filter);
        SDL_SetNumberProperty(properties, SDL_PROP_FILE_DIALOG_NFILTERS_NUMBER, 1);
        for (;;)
        {
            std::promise<std::string> result;
            auto answer = result.get_future();
            SDL_ShowFileDialogWithProperties(SDL_FILEDIALOG_OPENFILE, [](void* user, const char* const* files, int)
            {
                if (!files)
                    LogLine("Cannot open the disc chooser: {}", SDL_GetError());
                static_cast<std::promise<std::string>*>(user)->set_value(files && *files ? *files : "");
            }, &result, properties);
            while (answer.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready)
            {
                SDL_Event event;
                SDL_WaitEventTimeout(&event, 20);
            }
            const std::string choice = answer.get();
            if (choice.empty())
                break;
            const std::filesystem::path candidate(reinterpret_cast<const char8_t*>(choice.c_str()));
            if (game::GameDisc::IsSupportedImage(candidate))
            {
                game = candidate;
                if (!cache.empty())
                    std::ofstream(saved, std::ios::binary) << choice;
                selected = true;
                break;
            }
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "bRunner", "Choose a readable BLACK Xbox ISO (USA or Europe).", nullptr);
        }
        SDL_DestroyProperties(properties);
        QuitSubsystem(SDL_INIT_VIDEO);
        return selected;
    }
}
