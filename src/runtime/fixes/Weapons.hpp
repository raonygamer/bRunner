#pragma once

namespace brunner::hooks
{
    class MidHooks;
}

namespace brunner::runtime::fixes
{
    // BLACK's weapons recoil, sway and zoom by a share of the way each step, and wait
    // between shots in whole steps of a thirtieth: above the console's frame rate they
    // settled faster and fired early. Their easing now follows the frame clock, and their
    // waits keep the console's cadence. Needs the frame clock.
    void timeWeaponsInFrameTime(hooks::MidHooks& hooks);

    // The player's running speed per step, likewise. Needs the frame clock.
    void movePlayerInFrameTime(hooks::MidHooks& hooks);
}
