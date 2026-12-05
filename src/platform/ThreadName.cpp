#include <brunner/platform/ThreadName.hpp>

#ifdef _WIN32
#include <string>
#include <windows.h>
#else
#include <algorithm>
#include <array>
#include <pthread.h>
#endif

namespace brunner::platform
{
    void nameThisThread(std::string_view name) noexcept
    {
#ifdef _WIN32
        const std::wstring text(name.begin(), name.end());
        SetThreadDescription(GetCurrentThread(), text.c_str());
#else
        // pthread_setname_np takes at most 15 characters and the terminator.
        std::array<char, 16> text = {};
        std::copy_n(name.begin(), std::min(name.size(), text.size() - 1), text.begin());
        pthread_setname_np(pthread_self(), text.data());
#endif
    }
}
