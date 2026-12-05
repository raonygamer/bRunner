#include "runtime/fixes/FrontEnd.hpp"

#include "frontend/FrontEndLayout.hpp"
#include "game/CodeSearch.hpp"
#include "runtime/fixes/CodeSite.hpp"
#include "runtime/fixes/FrameClock.hpp"
#include "runtime/fixes/WorldLayout.hpp"

#include <bjit/Recompiler.hpp>

#include <algorithm>
#include <array>
#include <chrono>

namespace brunner::runtime::fixes
{
    namespace
    {
        using Clock = std::chrono::steady_clock;

        // The front end's update (0x124330), with the milliseconds of its step in EAX, as
        // _ftol truncated them from its clock's Delta: mov [esp+0xC], eax; mov al,
        // [ebp+0x390F]. They go on to the Flash player's tick at 0x124625.
        constexpr CodeSite s_MenuStep{ 0x00124351, "89 44 24 0C 8A 85 0F 39 00 00 84 C0" };

        // The front end's update of its film player, with the front end in EBP: lea eax,
        // [ebp+0x4C]; call 0x209DC0; cmp dword [ebp+0x1F4], 0x37.
        constexpr CodeSite s_FilmUpdate{ 0x0020F0DE, "8D 45 4C E8 ? ? ? ? 83 BD F4 01 00 00 37" };
        // The film player's states in which its decoder runs.
        constexpr std::uint32_t s_FirstDecodingState = 4;
        constexpr std::uint32_t s_LastPlayingState = 0x1C;

        // The front end updates on the title's main thread only.
        Clock::time_point s_LastMenuStep{};
        float s_MenuCarry = 0.f;

        void stepMenus(bjit::InstructionContext& context)
        {
            const Clock::time_point now = Clock::now();
            const float seconds = std::chrono::duration<float>(now - s_LastMenuStep).count();
            s_LastMenuStep = now;
            s_MenuCarry += std::min(seconds, FrameClock::retailSeconds()) * 1000.f;
            const auto milliseconds = static_cast<std::uint32_t>(s_MenuCarry);
            s_MenuCarry -= static_cast<float>(milliseconds);
            context.registerValue(bjit::Register::EAX) = milliseconds;
        }

        void timeFilm(bjit::InstructionContext& context)
        {
            const auto* frontEnd = bjit::toPointer<const frontend::layout::FrontEnd>(context.registerValue(bjit::Register::EBP));
            const frontend::layout::FilmPlayer& player = frontEnd->Films;
            const layout::Game* game = layout::Game::get();
            if (!game || !player.Movie || player.State < s_FirstDecodingState || player.State > s_LastPlayingState)
            {
                return;
            }
            frontend::layout::FilmMovie* movie = player.Movie.get();
            movie->FrameLength = FrameClock::retailSeconds();
            movie->ClockStep = game->Timer.Delta;
        }
    }

    void timeMenusInFrameTime(bjit::Recompiler& recompiler)
    {
        constexpr std::array sites{ s_MenuStep };
        if (present(game::CodeSearch(recompiler), "the menus' timing", sites))
        {
            recompiler.hookManager().hookInstruction(s_MenuStep.Address, &stepMenus);
        }
    }

    void timeFilmsInFrameTime(bjit::Recompiler& recompiler)
    {
        constexpr std::array sites{ s_FilmUpdate };
        if (present(game::CodeSearch(recompiler), "the films' timing", sites))
        {
            recompiler.hookManager().hookInstruction(s_FilmUpdate.Address, &timeFilm);
        }
    }
}
