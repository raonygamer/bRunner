#include "render/vulkan/VulkanLoader.hpp"

#include "platform/VulkanLibrary.hpp"

#include <utility>

namespace runner::render
{
    std::unique_ptr<VulkanLoader> VulkanLoader::load()
    {
        std::optional<platform::SharedLibrary> library = platform::openVulkanLibrary();
        if (!library)
        {
            return nullptr;
        }
        const auto getInstanceProcAddr = library->function<PFN_vkGetInstanceProcAddr>("vkGetInstanceProcAddr");
        std::unique_ptr<VulkanLoader> loader(new VulkanLoader(std::move(*library)));
        loader->vkGetInstanceProcAddr = getInstanceProcAddr;
        if (!loader->vkGetInstanceProcAddr)
        {
            return nullptr;
        }
#define RUNNER_VULKAN_LOAD(name) loader->name = reinterpret_cast<PFN_##name>(loader->vkGetInstanceProcAddr(nullptr, #name));
        RUNNER_VULKAN_GLOBAL_FUNCTIONS(RUNNER_VULKAN_LOAD)
#undef RUNNER_VULKAN_LOAD
        // vkEnumerateInstanceVersion is missing from Vulkan 1.0 loaders, which are too old
        // for the renderer anyway.
        if (!loader->vkCreateInstance || !loader->vkEnumerateInstanceVersion)
        {
            return nullptr;
        }
        return loader;
    }

    VulkanLoader::VulkanLoader(platform::SharedLibrary library) noexcept :
        m_Library(std::move(library))
    {
    }

    VulkanLoader::~VulkanLoader() = default;

    bool VulkanLoader::loadInstanceFunctions(VkInstance instance)
    {
        bool complete = true;
#define RUNNER_VULKAN_LOAD(name)                                                 \
    name = reinterpret_cast<PFN_##name>(vkGetInstanceProcAddr(instance, #name)); \
    complete = complete && name;
        RUNNER_VULKAN_INSTANCE_FUNCTIONS(RUNNER_VULKAN_LOAD)
#undef RUNNER_VULKAN_LOAD
        return complete;
    }

    void VulkanLoader::loadDebugFunctions(VkInstance instance)
    {
#define RUNNER_VULKAN_LOAD(name) name = reinterpret_cast<PFN_##name>(vkGetInstanceProcAddr(instance, #name));
        RUNNER_VULKAN_DEBUG_FUNCTIONS(RUNNER_VULKAN_LOAD)
#undef RUNNER_VULKAN_LOAD
    }

    bool VulkanLoader::loadDeviceFunctions(VkDevice device)
    {
        bool complete = true;
#define RUNNER_VULKAN_LOAD(name)                                             \
    name = reinterpret_cast<PFN_##name>(vkGetDeviceProcAddr(device, #name)); \
    complete = complete && name;
        RUNNER_VULKAN_DEVICE_FUNCTIONS(RUNNER_VULKAN_LOAD)
#undef RUNNER_VULKAN_LOAD
#define RUNNER_VULKAN_LOAD(name, suffix)                                             \
    name = reinterpret_cast<PFN_##name>(vkGetDeviceProcAddr(device, #name #suffix)); \
    complete = complete && name;
        RUNNER_VULKAN_EXTENSION_DEVICE_FUNCTIONS(RUNNER_VULKAN_LOAD)
#undef RUNNER_VULKAN_LOAD
        return complete;
    }

    bool VulkanLoader::loadSurfaceFunctions(VkInstance instance)
    {
        bool complete = true;
#define RUNNER_VULKAN_LOAD(name)                                                 \
    name = reinterpret_cast<PFN_##name>(vkGetInstanceProcAddr(instance, #name)); \
    complete = complete && name;
        RUNNER_VULKAN_SURFACE_FUNCTIONS(RUNNER_VULKAN_LOAD)
#undef RUNNER_VULKAN_LOAD
        return complete;
    }

    bool VulkanLoader::loadSwapchainFunctions(VkDevice device)
    {
        bool complete = true;
#define RUNNER_VULKAN_LOAD(name)                                             \
    name = reinterpret_cast<PFN_##name>(vkGetDeviceProcAddr(device, #name)); \
    complete = complete && name;
        RUNNER_VULKAN_SWAPCHAIN_FUNCTIONS(RUNNER_VULKAN_LOAD)
#undef RUNNER_VULKAN_LOAD
        return complete;
    }

    bool VulkanLoader::loadPushDescriptorFunctions(VkDevice device)
    {
        bool complete = true;
#define RUNNER_VULKAN_LOAD(name)                                             \
    name = reinterpret_cast<PFN_##name>(vkGetDeviceProcAddr(device, #name)); \
    complete = complete && name;
        RUNNER_VULKAN_PUSH_DESCRIPTOR_FUNCTIONS(RUNNER_VULKAN_LOAD)
#undef RUNNER_VULKAN_LOAD
        return complete;
    }
}
