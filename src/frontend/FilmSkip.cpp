#include "frontend/FilmSkip.hpp"

#include "frontend/FrontEndLayout.hpp"
#include "game/CodeSearch.hpp"

#include <bjit/Recompiler.hpp>

namespace brunner::frontend
{
    namespace
    {
        // The front end's update, as it updates its film player, with the front end in EBP:
        // lea eax, [ebp+0x4C]; call 0x209DC0; cmp dword [ebp+0x1F4], 0x37 (0x20F0DE).
        constexpr const char* s_FilmUpdate = "8D 45 4C E8 ? ? ? ? 83 BD F4 01 00 00 37";

        void skipFilm(bjit::InstructionContext& context)
        {
            auto* frontEnd = bjit::toPointer<layout::FrontEnd>(context.registerValue(bjit::Register::EBP));
            const std::uint32_t film = frontEnd->Film;
            const bool background = film < layout::FilmCount && bjit::toPointer<const layout::FilmEntry>(layout::FilmTable)[film].Background;
            if (!background && frontEnd->Films.State >= 2 && frontEnd->Films.State <= 0x1C)
            {
                frontEnd->Films.Skip = 1;
            }
        }
    }

    void skipFilms(bjit::Recompiler& recompiler)
    {
        if (const auto address = game::CodeSearch(recompiler).find(".text", s_FilmUpdate))
        {
            recompiler.hookManager().hookInstruction(*address, &skipFilm);
        }
    }
}
