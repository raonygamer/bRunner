#include "platform/LogOutput.hpp"

#include <cstdio>
#include <print>
#include <string>

#ifdef __ANDROID__
#include <android/log.h>
#endif

namespace runner::platform
{
    void writeLogLine(std::string_view line)
    {
#ifdef __ANDROID__
        __android_log_write(ANDROID_LOG_INFO, "bRunner", std::string(line).c_str());
#else
        std::println(stderr, "{}", line);
#endif
    }
}
