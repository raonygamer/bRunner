#include "platform/SharedLibrary.hpp"

namespace runner::platform
{
    std::string_view SharedLibrary::GetSystemName() noexcept
    {
#ifdef __ANDROID__
        return "android";
#elif defined(__aarch64__)
        return "linux-aarch64";
#else
        return "linux";
#endif
    }
}
