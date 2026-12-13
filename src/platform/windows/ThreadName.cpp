#include <runner/platform/ThreadName.hpp>

#include <string>
#include <windows.h>

namespace runner::platform
{
    std::uint32_t GetNativeThreadID() noexcept
    {
        return static_cast<std::uint32_t>(GetCurrentThreadId());
    }

    void NameThisThread(std::string_view name)
    {
        IdentifyThisThread(name);
        const std::wstring text(name.begin(), name.end());
        SetThreadDescription(GetCurrentThread(), text.c_str());
    }
}
