#include "platform/SharedLibrary.hpp"

namespace runner::platform
{
    std::string_view SharedLibrary::GetSystemName() noexcept
    {
#ifdef __ANDROID__
        return "android";
#else
        return "linux";
#endif
    }
}
