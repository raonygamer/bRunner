#pragma once

#include <SDL3/SDL_events.h>

namespace runner::tests::platformevents
{
    /// Delivers a lifecycle notification to event watchers without pumping a window loop.
    /// @param foreground Whether to resume the app or suspend it.
    /// @return True if SDL accepted the notification.
    inline bool SetForeground(bool foreground)
    {
        SDL_Event event{};
        event.type = foreground ? SDL_EVENT_DID_ENTER_FOREGROUND : SDL_EVENT_WILL_ENTER_BACKGROUND;
        return SDL_PushEvent(&event);
    }
}
