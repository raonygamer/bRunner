#pragma once

#include <bjit/Recompiler.hpp>

namespace brunner::hooks
{
    class MidHooks;
}

namespace brunner::game
{
    // BLACK ends each frame by giving its other threads the console's one processor: in most
    // of the game, by sleeping a millisecond every third frame. The game's threads have
    // processors of their own here, and the sleep cost the frame a millisecond each time,
    // over a quarter of the game thread's time at high frame rates. The yield now gives the
    // processor up without sleeping. The longer sleeps the game paces some of its states
    // with are left as they are.
    void yieldWithoutSleeping(hooks::MidHooks& hooks, bjit::Recompiler& recompiler);
}
