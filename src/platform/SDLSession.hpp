#pragma once

#include <SDL3/SDL_init.h>

namespace runner::platform
{
    /// Releases the platform object's SDL subsystem references and shuts SDL down when the last one goes away.
    ///
    /// @param subsystem Subsystem flags acquired by this object.
    /// @note SDL initialization and cleanup belong to the platform layer.
    inline void QuitSubsystem(SDL_InitFlags subsystem)
    {
        SDL_QuitSubSystem(subsystem);
        if (SDL_WasInit(0) == 0)
        {
            SDL_Quit();
        }
    }
}
