#pragma once

#include <string_view>

namespace runner
{
    /// Accept legacy basenames or one library under the system's ABI directory.
    /// @param system Manifest key.
    /// @param name Package-relative library path.
    /// @return Whether the path has exactly the permitted components.
    constexpr bool IsModLibrary(std::string_view system, std::string_view name) noexcept
    {
        if (name.contains('/'))
        {
            const std::string_view prefix = system == "windows" ? "lib/windows/amd64/" : system == "linux" ? "lib/linux/amd64/"
                                                                                     : system == "android" ? "lib/android/aarch64/"
                                                                                                           : "";
            if (prefix.empty() || !name.starts_with(prefix))
                return false;
            name.remove_prefix(prefix.size());
        }
        return !name.empty() && name != "." && name != ".." && !name.contains('\0') && name.find_first_of("/\\:") == std::string_view::npos;
    }
}
