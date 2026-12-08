#include <runner/platform/ThreadName.hpp>

#include <string>
#include <windows.h>

namespace runner::platform
{
    void nameThisThread(std::string_view name) noexcept
    {
        const std::wstring text(name.begin(), name.end());
        SetThreadDescription(GetCurrentThread(), text.c_str());
    }
}
