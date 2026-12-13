#include "platform/VulkanLibrary.hpp"

namespace runner::platform
{
    std::optional<SharedLibrary> OpenVulkanLibrary()
    {
        for (const char* name : { "libvulkan.so.1", "libvulkan.so" })
        {
            if (std::expected<SharedLibrary, std::string> library = SharedLibrary::Open(name))
            {
                return std::move(*library);
            }
        }
        return std::nullopt;
    }
}
