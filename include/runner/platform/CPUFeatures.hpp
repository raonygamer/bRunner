#pragma once

#include <runner/Export.hpp>

namespace runner::platform
{
    /// Vector extensions supported by both the processor and the system that saves its registers.
    struct CPUFeatures
    {
        bool AVX2 = false;     ///< Whether code can use AVX2 integer operations.
        bool AVX512F = false;  ///< Whether the AVX-512 foundation instructions and register state are available.
        bool AVX512BW = false; ///< Whether AVX-512 byte and word instructions are available with AVX512F.
    };

    /// Reports usable vector extensions, testing the host only once.
    ///
    /// @return Process-wide feature flags, all false on a CPU without the listed extensions.
    RUNNER_API const CPUFeatures& GetCPUFeatures() noexcept;
}
