#include "render/vulkan/VulkanLoader.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace runner::render
{
    namespace
    {
        void* openLibrary()
        {
#ifdef _WIN32
            return LoadLibraryA("vulkan-1.dll");
#else
            void* library = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
            return library ? library : dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
#endif
        }

        void* librarySymbol(void* library, const char* name)
        {
#ifdef _WIN32
            return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(library), name));
#else
            return dlsym(library, name);
#endif
        }

        void closeLibrary(void* library)
        {
#ifdef _WIN32
            FreeLibrary(static_cast<HMODULE>(library));
#else
            dlclose(library);
#endif
        }
    }

    std::unique_ptr<VulkanLoader> VulkanLoader::load()
    {
        void* library = openLibrary();
        if (!library)
        {
            return nullptr;
        }
        std::unique_ptr<VulkanLoader> loader(new VulkanLoader(library));
        loader->vkGetInstanceProcAddr = reinterpret_cast<PFN_vkGetInstanceProcAddr>(librarySymbol(library, "vkGetInstanceProcAddr"));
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

    VulkanLoader::VulkanLoader(void* library) noexcept :
        m_Library(library)
    {
    }

    VulkanLoader::~VulkanLoader()
    {
        closeLibrary(m_Library);
    }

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
