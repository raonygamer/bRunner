#include "platform/LogOutput.hpp"

#include <cstdio>
#include <print>

namespace runner::platform
{
    void writeLogLine(std::string_view line)
    {
        std::println(stderr, "{}", line);
    }
}
