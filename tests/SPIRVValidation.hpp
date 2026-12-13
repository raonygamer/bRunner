#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

namespace runner::tests
{
    // Checks a module with spirv-val where the build found one, for Vulkan 1.1; where it
    // did not, only that it starts as a module does.
    bool IsValid(const std::vector<std::uint32_t>& module, std::string_view name);
}
