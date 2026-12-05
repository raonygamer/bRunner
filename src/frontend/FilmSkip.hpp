#pragma once

namespace brunner::hooks
{
    class MidHooks;
}

namespace brunner::frontend
{
    // Ends each of the front end's films as it starts, as a press would, except the menus'
    // looping backgrounds: for test runs, which reach gameplay without sitting through them.
    void skipFilms(hooks::MidHooks& hooks);
}
