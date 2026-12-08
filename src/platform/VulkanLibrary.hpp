#pragma once

#include "platform/SharedLibrary.hpp"

#include <optional>

namespace runner::platform
{
    // The system's Vulkan loader, by the names it goes by here; none where it has none.
    std::optional<SharedLibrary> openVulkanLibrary();
}
