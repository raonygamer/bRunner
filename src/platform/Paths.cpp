#include <runner/platform/Paths.hpp>

namespace runner::platform
{
    std::filesystem::path GetExecutableDirectory()
    {
        const auto path = GetExecutablePath();
        return path.empty() ? std::filesystem::current_path() : path.parent_path();
    }
}
