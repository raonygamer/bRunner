#pragma once

#include "game/Revision.hpp"

#include <span>
#include <string_view>

namespace brunner::game
{
    class CodeSearch;
}

namespace brunner::runtime::fixes
{
    // An instruction a fix hooks, at its address in the USA release, and the code that shows
    // it is there, in libhat's notation, with the addresses in it left out: they differ
    // between the releases.
    struct CodeSite
    {
        game::USAAddress Address;
        std::string_view Code;
    };

    // Whether every site holds its code. A fix hooks all of its sites or none, so that a
    // game whose code differs runs unfixed rather than with hooks in the wrong places; the
    // first site that differs is logged.
    bool present(const game::CodeSearch& code, std::string_view fix, std::span<const CodeSite> sites);
}
