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
        /// Whether the processor has AVX512BW: CPUID leaf 7's EBX bit 30. SDL does not ask.
        ///
        /// @return False also where the processor has no leaf 7.
        /// @note Says nothing of whether the system saves the registers; GetCPUFeatures checks
        /// that through AVX512F.
        bool ProcessorHasAVX512BW() noexcept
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

    const CPUFeatures& GetCPUFeatures() noexcept
    {
        // SDL checks the system's support as well as the processor's; it needs no
        // initialization. The system saves AVX-512's state for all of its instructions, so
        // AVX512BW stands where AVX512F does.
        static const CPUFeatures Features = []
        {
            CPUFeatures features;
            features.AVX2 = SDL_HasAVX2();
            features.AVX512F = SDL_HasAVX512F();
            features.AVX512BW = features.AVX512F && ProcessorHasAVX512BW();
            return features;
        }();
        return Features;
    }
}
