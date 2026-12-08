#include "platform/SharedLibrary.hpp"

namespace runner::platform
{
    std::string_view SharedLibrary::systemName() noexcept
    {
        return "windows";
    }
}
