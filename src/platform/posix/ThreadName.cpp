#include <runner/platform/ThreadName.hpp>

#include <algorithm>
#include <array>
#include <pthread.h>
#include <unistd.h>

namespace runner::platform
{
    std::uint32_t GetNativeThreadID() noexcept
    {
        return static_cast<std::uint32_t>(gettid());
    }

    void NameThisThread(std::string_view name)
    {
        IdentifyThisThread(name);
        // pthread_setname_np takes at most 15 characters and the terminator.
        std::array<char, 16> text = {};
        std::copy_n(name.begin(), std::min(name.size(), text.size() - 1), text.begin());
        pthread_setname_np(pthread_self(), text.data());
    }
}
