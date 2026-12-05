#include "runtime/fixes/GameFixes.hpp"

#include "runtime/fixes/FrameClock.hpp"
#include "runtime/fixes/FrontEnd.hpp"
#include "runtime/fixes/LoaderWait.hpp"
#include "runtime/fixes/Physics.hpp"
#include "runtime/fixes/ProfileMessages.hpp"
#include "runtime/fixes/SoundCountdowns.hpp"
#include "runtime/fixes/Weapons.hpp"

namespace brunner::runtime::fixes
{
    GameFixes GameFixes::install(bjit::Recompiler& recompiler, bool consoleTiming)
    {
        GameFixes fixes;
        skipLoaderWait(recompiler);
        shortenProfileMessages(recompiler);
        // The rest scale what the game does each step by the frame clock's.
        if (consoleTiming || !FrameClock::install(recompiler))
        {
            return fixes;
        }
        fixes.FrameTime = true;
        countSoundsInConsoleFrames(recompiler);
        stepPhysicsInFrameTime(recompiler);
        stepDebrisInFrameTime(recompiler);
        timeWeaponsInFrameTime(recompiler);
        movePlayerInFrameTime(recompiler);
        timeMenusInFrameTime(recompiler);
        timeFilmsInFrameTime(recompiler);
        return fixes;
    }
}
