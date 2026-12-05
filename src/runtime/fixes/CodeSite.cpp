#include "runtime/fixes/CodeSite.hpp"

#include "Log.hpp"
#include "game/CodeSearch.hpp"

namespace brunner::runtime::fixes
{
    bool present(const game::CodeSearch& code, std::string_view fix, std::span<const CodeSite> sites)
    {
        for (const CodeSite& site : sites)
        {
            if (!code.matches(site.Address, site.Code))
            {
                logLine("fixes: {} left out: the game's code at {:#010x} differs", fix, bjit::Address{ site.Address });
                return false;
            }
        }
        return true;
    }
}
