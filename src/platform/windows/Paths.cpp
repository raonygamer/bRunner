#include <runner/platform/Paths.hpp>

#include <string>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

namespace runner::platform
{
    std::filesystem::path GetExecutablePath()
    {
        std::wstring path(32768, wchar_t{});
        const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (!length || length == path.size())
            return {};
        path.resize(length);
        return path;
    }

    std::filesystem::path GetPerfMapPath()
    {
        return {};
    }
}
