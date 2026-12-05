#pragma once

#include <bjit/Recompiler.hpp>

namespace brunner::hooks
{
    class MidHooks;
}

namespace brunner::runtime::fixes
{
    // What BLACK assumed of the console that does not hold here, fixed in its code. Place
    // before the title runs.
    struct GameFixes
    {
        // With consoleTiming, the game keeps the console's 30 frames a second and its steps
        // of a thirtieth, and only the fixes that do not depend on the frame rate apply.
        static GameFixes install(hooks::MidHooks& hooks, bjit::Recompiler& recompiler, bool consoleTiming);

        // Whether the game's clock follows the time frames take, so that the game may run
        // at the display's rate rather than the console's.
        bool FrameTime = false;
    };
}
