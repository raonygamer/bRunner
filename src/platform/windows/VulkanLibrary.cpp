#include "platform/VulkanLibrary.hpp"

namespace runner::platform
{
    std::optional<SharedLibrary> OpenVulkanLibrary()
    {
        for (const char* name : { "vulkan-1.dll" })
        {
            if (std::expected<SharedLibrary, std::string> library = SharedLibrary::Open(name))
            {
                return std::move(*library);
            }
        }
        return std::nullopt;
    }
}
