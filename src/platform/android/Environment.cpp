#include <runner/platform/android/Environment.hpp>

#include <SDL3/SDL.h>

namespace runner::platform::android
{
    void* GetJNIEnvironment() noexcept
    {
        return SDL_GetAndroidJNIEnv();
    }
}
