#include <runner/platform/CPUFeatures.hpp>

#include <SDL3/SDL_cpuinfo.h>

#ifdef _MSC_VER
#include <intrin.h>
#else
#include <cpuid.h>
#endif

namespace runner::platform
{
    namespace
    {
        // Whether the processor has AVX512BW: CPUID leaf 7's EBX bit 30. SDL does not ask.
        bool processorHasAVX512BW() noexcept
        {
            constexpr unsigned AVX512BWBit = 1u << 30;
#ifdef _MSC_VER
            int registers[4] = {};
            __cpuid(registers, 0);
            if (registers[0] < 7)
            {
                return false;
            }
            __cpuidex(registers, 7, 0);
            return (static_cast<unsigned>(registers[1]) & AVX512BWBit) != 0;
#else
            unsigned eax = 0;
            unsigned ebx = 0;
            unsigned ecx = 0;
            unsigned edx = 0;
            return __get_cpuid_count(7, 0, &eax, &ebx, &ecx, &edx) && (ebx & AVX512BWBit) != 0;
#endif
        }
    }

    const CPUFeatures& cpuFeatures() noexcept
    {
        // SDL checks the system's support as well as the processor's; it needs no
        // initialization. The system saves AVX-512's state for all of its instructions, so
        // AVX512BW stands where AVX512F does.
        static const CPUFeatures s_Features = []
        {
            CPUFeatures features;
            features.AVX2 = SDL_HasAVX2();
            features.AVX512F = SDL_HasAVX512F();
            features.AVX512BW = features.AVX512F && processorHasAVX512BW();
            return features;
        }();
        return s_Features;
    }
}
