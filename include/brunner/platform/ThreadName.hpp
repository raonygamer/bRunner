#pragma once

#include <brunner/Export.hpp>

#include <string_view>

namespace brunner::platform
{
    // Names the calling thread for debuggers and profilers. Some systems keep only the
    // first 15 characters.
    BRUNNER_API void nameThisThread(std::string_view name) noexcept;
}
