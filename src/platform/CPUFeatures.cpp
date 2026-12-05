#include "platform/CPUFeatures.hpp"

#include <SDL3/SDL_cpuinfo.h>

namespace brunner::platform
{
    const CPUFeatures& cpuFeatures() noexcept
    {
        // SDL checks the system's support as well as the processor's; it needs no
        // initialization.
        static const CPUFeatures s_Features{ SDL_HasAVX2(), SDL_HasAVX512F() };
        return s_Features;
    }
}
