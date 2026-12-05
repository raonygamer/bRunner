#pragma once

#include <cstdio>

namespace brunner::platform
{
    // Whether text written to stream reaches a terminal that shows ANSI colors, enabling
    // them where the console needs it. False where NO_COLOR is set, as no-color.org asks.
    bool supportsColor(std::FILE* stream);
}
