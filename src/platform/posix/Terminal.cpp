#include <runner/platform/Terminal.hpp>

#include <cstdlib>
#include <string_view>
#include <unistd.h>

namespace runner::platform
{
    bool SupportsColor(std::FILE* stream)
    {
        if (const char* noColor = std::getenv("NO_COLOR"); noColor && *noColor)
        {
            return false;
        }
        if (!isatty(fileno(stream)))
        {
            return false;
        }
        const char* terminal = std::getenv("TERM");
        return terminal && std::string_view(terminal) != "dumb";
    }
}
