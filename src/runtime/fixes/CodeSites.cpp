#include "runtime/fixes/CodeSites.hpp"

#include "Log.hpp"
#include "hooks/MidHooks.hpp"

namespace brunner::runtime::fixes
{
    bool present(const hooks::MidHooks& hooks, std::string_view fix, std::span<const CodeSite> sites)
    {
        for (const CodeSite& site : sites)
        {
            if (!hooks.matches(site.Address, site.Code))
            {
                logLine("fixes: {} left out: the game's code at {:#010x} differs", fix, bjit::Address{ site.Address });
                return false;
            }
        }
        return true;
    }
}
