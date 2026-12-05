#pragma once

#include <cstdio>
#include <format>
#include <print>
#include <utility>

namespace brunner
{
    // Diagnostics for whoever runs bRunner, a line at a time on standard error.
    template <typename... Arguments>
    void logLine(std::format_string<Arguments...> format, Arguments&&... arguments)
    {
        std::println(stderr, format, std::forward<Arguments>(arguments)...);
    }
}
