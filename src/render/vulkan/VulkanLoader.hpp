#pragma once

#define VK_NO_PROTOTYPES
#include <runner/platform/SharedLibrary.hpp>

#include <vulkan/vulkan.h>

#include <memory>

/// Lists the Vulkan functions resolved before instance creation.
///
/// @param X Macro applied to each global entry point name.
#define RUNNER_VULKAN_GLOBAL_FUNCTIONS(X) \
    X(vkCreateInstance)                   \
    X(vkEnumerateInstanceVersion)         \
    X(vkEnumerateInstanceLayerProperties) \
    X(vkEnumerateInstanceExtensionProperties)

/// Lists required functions resolved through the instance.
///
/// @param X Macro applied to each instance function name.
#define RUNNER_VULKAN_INSTANCE_FUNCTIONS(X)     \
    X(vkDestroyInstance)                        \
    X(vkEnumeratePhysicalDevices)               \
    X(vkGetPhysicalDeviceProperties)            \
    X(vkGetPhysicalDeviceFeatures2)             \
    X(vkGetPhysicalDeviceProperties2)           \
    X(vkGetPhysicalDeviceQueueFamilyProperties) \
    X(vkGetPhysicalDeviceMemoryProperties)      \
    X(vkGetPhysicalDeviceImageFormatProperties) \
    X(vkGetPhysicalDeviceFormatProperties)      \
    X(vkEnumerateDeviceExtensionProperties)     \
    X(vkCreateDevice)                           \
    X(vkGetDeviceProcAddr)

/// Lists VK_EXT_debug_utils functions for validation runs.
///
/// @param X Macro applied to each debug messenger function name.
#define RUNNER_VULKAN_DEBUG_FUNCTIONS(X) \
    X(vkCreateDebugUtilsMessengerEXT)    \
    X(vkDestroyDebugUtilsMessengerEXT)

/// Lists VK_KHR_surface operations for a windowed instance.
///
/// @param X Macro applied to each surface function name.
#define RUNNER_VULKAN_SURFACE_FUNCTIONS(X)       \
    X(vkDestroySurfaceKHR)                       \
    X(vkGetPhysicalDeviceSurfaceSupportKHR)      \
    X(vkGetPhysicalDeviceSurfaceCapabilitiesKHR) \
    X(vkGetPhysicalDeviceSurfaceFormatsKHR)      \
    X(vkGetPhysicalDeviceSurfacePresentModesKHR)

/// Lists VK_KHR_swapchain operations required for presentation.
///
/// @param X Macro applied to each swapchain function name.
#define RUNNER_VULKAN_SWAPCHAIN_FUNCTIONS(X) \
    X(vkCreateSwapchainKHR)                  \
    X(vkDestroySwapchainKHR)                 \
    X(vkGetSwapchainImagesKHR)               \
    X(vkAcquireNextImageKHR)                 \
    X(vkQueuePresentKHR)

/// Lists core commands resolved through a logical device.
///
/// @param X Macro applied to each device function name.
#define RUNNER_VULKAN_DEVICE_FUNCTIONS(X) \
    X(vkDestroyDevice)                    \
    X(vkGetDeviceQueue)                   \
    X(vkDeviceWaitIdle)                   \
    X(vkCreateCommandPool)                \
    X(vkDestroyCommandPool)               \
    X(vkResetCommandPool)                 \
    X(vkAllocateCommandBuffers)           \
    X(vkBeginCommandBuffer)               \
    X(vkEndCommandBuffer)                 \
    X(vkCreateSemaphore)                  \
    X(vkDestroySemaphore)                 \
    X(vkCreateQueryPool)                  \
    X(vkDestroyQueryPool)                 \
    X(vkCmdResetQueryPool)                \
    X(vkCmdWriteTimestamp)                \
    X(vkGetQueryPoolResults)              \
    X(vkCreateImage)                      \
    X(vkDestroyImage)                     \
    X(vkGetImageMemoryRequirements)       \
    X(vkAllocateMemory)                   \
    X(vkFreeMemory)                       \
    X(vkBindImageMemory)                  \
    X(vkCreateImageView)                  \
    X(vkDestroyImageView)                 \
    X(vkCmdClearAttachments)              \
    X(vkCmdClearColorImage)               \
    X(vkCmdBlitImage)                     \
    X(vkCmdCopyImage)                     \
    X(vkCreateBuffer)                     \
    X(vkDestroyBuffer)                    \
    X(vkGetBufferMemoryRequirements)      \
    X(vkBindBufferMemory)                 \
    X(vkMapMemory)                        \
    X(vkCreateShaderModule)               \
    X(vkDestroyShaderModule)              \
    X(vkCreateDescriptorSetLayout)        \
    X(vkDestroyDescriptorSetLayout)       \
    X(vkCreatePipelineLayout)             \
    X(vkDestroyPipelineLayout)            \
    X(vkCreateDescriptorPool)             \
    X(vkDestroyDescriptorPool)            \
    X(vkResetDescriptorPool)              \
    X(vkAllocateDescriptorSets)           \
    X(vkUpdateDescriptorSets)             \
    X(vkCreateSampler)                    \
    X(vkDestroySampler)                   \
    X(vkCreatePipelineCache)              \
    X(vkDestroyPipelineCache)             \
    X(vkGetPipelineCacheData)             \
    X(vkCreateGraphicsPipelines)          \
    X(vkDestroyPipeline)                  \
    X(vkCmdBindPipeline)                  \
    X(vkCmdBindDescriptorSets)            \
    X(vkCmdBindVertexBuffers)             \
    X(vkCmdBindIndexBuffer)               \
    X(vkCmdDraw)                          \
    X(vkCmdDrawIndexed)                   \
    X(vkCmdSetViewport)                   \
    X(vkCmdSetScissor)                    \
    X(vkCmdSetStencilCompareMask)         \
    X(vkCmdSetStencilWriteMask)           \
    X(vkCmdSetStencilReference)           \
    X(vkCmdSetDepthBias)                  \
    X(vkCmdSetBlendConstants)             \
    X(vkCmdCopyBufferToImage)             \
    X(vkCmdCopyBuffer)

/// Lists required extension commands promoted to core in Vulkan 1.2 or 1.3.
///
/// @param X Macro receiving the core name and the suffix used to look up the extension name.
#define RUNNER_VULKAN_EXTENSION_DEVICE_FUNCTIONS(X) \
    X(vkQueueSubmit2, KHR)                          \
    X(vkWaitSemaphores, KHR)                        \
    X(vkGetSemaphoreCounterValue, KHR)              \
    X(vkCmdPipelineBarrier2, KHR)                   \
    X(vkCmdBeginRendering, KHR)                     \
    X(vkCmdEndRendering, KHR)                       \
    X(vkCmdSetCullMode, EXT)                        \
    X(vkCmdSetFrontFace, EXT)                       \
    X(vkCmdSetDepthTestEnable, EXT)                 \
    X(vkCmdSetDepthWriteEnable, EXT)                \
    X(vkCmdSetDepthCompareOp, EXT)                  \
    X(vkCmdSetStencilTestEnable, EXT)               \
    X(vkCmdSetStencilOp, EXT)                       \
    X(vkCmdSetDepthBiasEnable, EXT)

/// Lists optional device commands for pushing texture descriptors.
///
/// @param X Macro applied to each push descriptor function name.
#define RUNNER_VULKAN_PUSH_DESCRIPTOR_FUNCTIONS(X) \
    X(vkCmdPushDescriptorSetKHR)

namespace runner::render
{
    /// Owns the system Vulkan library and the entry points resolved from it at run time.
    ///
    /// Keeping resolution dynamic lets bRunner select a different backend if Vulkan is unavailable. Each member
    /// uses the Vulkan name of the operation it exposes.
    ///
    /// @note Keep the loader alive while calling its functions, and use each table with the instance or device it
    ///       was loaded for.
    class VulkanLoader
    {
    public:
        /// Opens the platform loader and resolves the global entry points.
        ///
        /// @return Owned dispatch table or null if the library, instance resolver, instance creation or version
        ///         query is unavailable.
        static std::unique_ptr<VulkanLoader> Load();

        /// Releases the system loader after the renderer has destroyed its Vulkan objects.
        ~VulkanLoader();
        /// Prevents copying a dispatch table independently of the library it uses.
        VulkanLoader(const VulkanLoader&) = delete;
        /// Keeps resolved pointers tied to the original library.
        VulkanLoader& operator=(const VulkanLoader&) = delete;

        /// Resolves device discovery, feature queries and device creation operations.
        ///
        /// @param instance Live Vulkan instance for the requested entry points.
        /// @return True if every required instance entry point was found.
        bool LoadInstanceFunctions(VkInstance instance);
        /// Resolves optional debug messenger functions for validation runs, leaving missing entries null.
        ///
        /// @param instance Live Vulkan instance for the requested entry points.
        void LoadDebugFunctions(VkInstance instance);
        /// Resolves core and required extension operations for a logical device.
        ///
        /// @param device Live logical device with the relevant extensions enabled.
        /// @return True if every required device entry point was found.
        bool LoadDeviceFunctions(VkDevice device);
        /// Resolves the window surface queries and destruction operation.
        ///
        /// @param instance Live Vulkan instance for the requested entry points.
        /// @return True if every required surface function was found.
        bool LoadSurfaceFunctions(VkInstance instance);
        /// Resolves presentation and swapchain management operations.
        ///
        /// @param device Live logical device with the relevant extensions enabled.
        /// @return True if all required VK_KHR_swapchain functions are available.
        bool LoadSwapchainFunctions(VkDevice device);
        /// Resolves the optional texture descriptor push operation.
        ///
        /// @param device Live logical device with the relevant extensions enabled.
        /// @return True if the device exposes the push command.
        bool LoadPushDescriptorFunctions(VkDevice device);

        /// Resolver exported by the loader for global and instance function lookup.
        PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr = nullptr;
/// Declares a typed dispatch slot initialized to null until lookup.
///
/// @param name Vulkan function and corresponding dispatch member name.
#define RUNNER_VULKAN_MEMBER(name) PFN_##name name = nullptr;
        RUNNER_VULKAN_GLOBAL_FUNCTIONS(RUNNER_VULKAN_MEMBER)
        RUNNER_VULKAN_INSTANCE_FUNCTIONS(RUNNER_VULKAN_MEMBER)
        RUNNER_VULKAN_DEBUG_FUNCTIONS(RUNNER_VULKAN_MEMBER)
        RUNNER_VULKAN_DEVICE_FUNCTIONS(RUNNER_VULKAN_MEMBER)
/// Declares an extension dispatch slot under its promoted core name.
///
/// @param name Core function name used for the member and pointer type.
/// @param suffix Extension suffix used only during lookup.
#define RUNNER_VULKAN_EXTENSION_MEMBER(name, suffix) PFN_##name name = nullptr;
        RUNNER_VULKAN_EXTENSION_DEVICE_FUNCTIONS(RUNNER_VULKAN_EXTENSION_MEMBER)
#undef RUNNER_VULKAN_EXTENSION_MEMBER
        RUNNER_VULKAN_SURFACE_FUNCTIONS(RUNNER_VULKAN_MEMBER)
        RUNNER_VULKAN_SWAPCHAIN_FUNCTIONS(RUNNER_VULKAN_MEMBER)
        RUNNER_VULKAN_PUSH_DESCRIPTOR_FUNCTIONS(RUNNER_VULKAN_MEMBER)
#undef RUNNER_VULKAN_MEMBER

    private:
        /// Takes ownership of a library before resolving its Vulkan functions.
        ///
        /// @param loaded Open system Vulkan library.
        explicit VulkanLoader(platform::SharedLibrary loaded) noexcept;

        platform::SharedLibrary library; ///< Keeps the module supplying the dispatch table loaded.
    };
}
