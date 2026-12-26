#include <runner/platform/LogOutput.hpp>

#include <cstdio>
#include <print>

namespace runner::platform
{
    void WriteLogLine(std::string_view line)
    {
        std::println(stderr, "{}", line);
    }
}
