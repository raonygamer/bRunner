#include <runner/platform/CPUFeatures.hpp>

namespace runner::platform
{
    const CPUFeatures& cpuFeatures() noexcept
    {
        // The features it describes are amd64's; this processor has none of them.
        static const CPUFeatures s_Features;
        return s_Features;
    }
}
