#include <runner/platform/Terminal.hpp>

#include <cstdlib>
#include <io.h>
#include <windows.h>

namespace runner::platform
{
    bool SupportsColor(std::FILE* stream)
    {
        if (const char* noColor = std::getenv("NO_COLOR"); noColor && *noColor)
        {
            return false;
        }
        const auto handle = reinterpret_cast<HANDLE>(_get_osfhandle(_fileno(stream)));
        DWORD mode = 0;
        if (handle == INVALID_HANDLE_VALUE || !GetConsoleMode(handle, &mode))
        {
            return false;
        }
        return (mode & ENABLE_VIRTUAL_TERMINAL_PROCESSING) != 0 || SetConsoleMode(handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
    }
}
