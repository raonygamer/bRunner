#include "runtime/fixes/LoaderWait.hpp"

#include "hooks/MidHooks.hpp"
#include "runtime/fixes/CodeSites.hpp"

#include <array>

namespace brunner::runtime::fixes
{
    namespace
    {
        // void stdcall (one argument), called at the end of each frame. Reads the world at
        // World::Current; while its loader works, Sleep(16) or Sleep(6) (0x1F9183, 0x1F9190),
        // and otherwise Sleep(1) on every third call (0x1F9195 to the ret 4).
        constexpr CodeSite s_WaitForLoader{ 0x001F9130, "8B 0D ? ? ? ? 85 C9 74 5B 83 B9" };
    }

    void skipLoaderWait(hooks::MidHooks& hooks, bjit::Recompiler& recompiler)
    {
        constexpr std::array sites{ s_WaitForLoader };
        if (present(hooks, "the loader's wait", sites))
        {
            recompiler.bindFunction(s_WaitForLoader.Address, [](bjit::CallFrame&)
            {
            }, bjit::CallingConvention::Stdcall, 1);
        }
    }
}
