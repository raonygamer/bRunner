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
            std::string_view prefix;
            if (system == "windows")
                prefix = "lib/windows/amd64/";
            else if (system == "android")
                prefix = "lib/android/aarch64/";
            else if (system == "linux")
                prefix = "lib/linux/amd64/";
            else if (system == "linux-aarch64")
                prefix = "lib/linux/aarch64/";
            if (prefix.empty() || !name.starts_with(prefix))
                return false;
            name.remove_prefix(prefix.size());
        }
        return !name.empty() && name != "." && name != ".." && !name.contains('\0') && name.find_first_of("/\\:") == std::string_view::npos;
    }
}
