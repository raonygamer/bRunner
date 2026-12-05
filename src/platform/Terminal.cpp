#include "platform/Terminal.hpp"

#include <cstdlib>
#include <string_view>

#ifdef _WIN32
#include <io.h>
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace brunner::platform
{
    bool supportsColor(std::FILE* stream)
    {
        if (const char* noColor = std::getenv("NO_COLOR"); noColor && *noColor)
        {
            return false;
        }
#ifdef _WIN32
        const auto handle = reinterpret_cast<HANDLE>(_get_osfhandle(_fileno(stream)));
        DWORD mode = 0;
        if (handle == INVALID_HANDLE_VALUE || !GetConsoleMode(handle, &mode))
        {
            return false;
        }
        return (mode & ENABLE_VIRTUAL_TERMINAL_PROCESSING) != 0 || SetConsoleMode(handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
#else
        if (!isatty(fileno(stream)))
        {
            return false;
        }
        const char* terminal = std::getenv("TERM");
        return terminal && std::string_view(terminal) != "dumb";
#endif
    }
}
