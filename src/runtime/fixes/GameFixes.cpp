#include "runtime/fixes/GameFixes.hpp"

#include "runtime/fixes/FrameClock.hpp"
#include "runtime/fixes/LoaderWait.hpp"
#include "runtime/fixes/Physics.hpp"
#include "runtime/fixes/ProfileMessages.hpp"
#include "runtime/fixes/SoundCountdowns.hpp"
#include "runtime/fixes/Weapons.hpp"

namespace brunner::runtime::fixes
{
    GameFixes GameFixes::install(hooks::MidHooks& hooks, bjit::Recompiler& recompiler, bool consoleTiming)
    {
        GameFixes fixes;
        skipLoaderWait(hooks, recompiler);
        shortenProfileMessages(hooks);
        // The rest scale what the game does each step by the frame clock's.
        if (consoleTiming || !FrameClock::install(hooks))
        {
            return fixes;
        }
        fixes.FrameTime = true;
        countSoundsInConsoleFrames(hooks);
        stepPhysicsInFrameTime(hooks);
        stepDebrisInFrameTime(hooks);
        timeWeaponsInFrameTime(hooks);
        movePlayerInFrameTime(hooks);
        return fixes;
    }
}
