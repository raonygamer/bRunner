#include <runner/platform/LogOutput.hpp>

#include <android/log.h>
#include <string>

namespace runner::platform
{
    void WriteLogLine(std::string_view line)
    {
        __android_log_write(ANDROID_LOG_INFO, "bRunner", std::string(line).c_str());
    }
}
