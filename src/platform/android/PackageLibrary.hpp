#pragma once

#include <runner/package/Path.hpp>

namespace runner::platform
{
    /// @param range Aligned stored member accessible to the platform linker.
    /// @param name Unique library name within the selected platform directory.
    /// @return Module handle or null to retry with an anonymous descriptor.
    void* OpenRange(const package::Range& range, const std::filesystem::path& name);
}
