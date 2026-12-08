#pragma once

#define VK_NO_PROTOTYPES
#include "platform/SharedLibrary.hpp"

#include <vulkan/vulkan.h>

#include <memory>

// The Vulkan functions bRunner calls, loaded from the system's Vulkan loader at run time,
// so that bRunner starts without one and falls back to another backend.
#define RUNNER_VULKAN_GLOBAL_FUNCTIONS(X) \
    X(vkCreateInstance)                   \
    X(vkEnumerateInstanceVersion)         \
    X(vkEnumerateInstanceLayerProperties) \
    X(vkEnumerateInstanceExtensionProperties)

#define RUNNER_VULKAN_INSTANCE_FUNCTIONS(X)     \
    X(vkDestroyInstance)                        \
    X(vkEnumeratePhysicalDevices)               \
    X(vkGetPhysicalDeviceProperties)            \
    X(vkGetPhysicalDeviceFeatures2)             \
    X(vkGetPhysicalDeviceProperties2)           \
    X(vkGetPhysicalDeviceQueueFamilyProperties) \
    X(vkGetPhysicalDeviceMemoryProperties)      \
    X(vkGetPhysicalDeviceFormatProperties)      \
    X(vkEnumerateDeviceExtensionProperties)     \
    X(vkCreateDevice)                           \
    X(vkGetDeviceProcAddr)

// Present only with VK_EXT_debug_utils, which validation runs enable.
#define RUNNER_VULKAN_DEBUG_FUNCTIONS(X) \
    X(vkCreateDebugUtilsMessengerEXT)    \
    X(vkDestroyDebugUtilsMessengerEXT)

// Present with a window: VK_KHR_surface and VK_KHR_swapchain.
#define RUNNER_VULKAN_SURFACE_FUNCTIONS(X)       \
    X(vkDestroySurfaceKHR)                       \
    X(vkGetPhysicalDeviceSurfaceSupportKHR)      \
    X(vkGetPhysicalDeviceSurfaceCapabilitiesKHR) \
    X(vkGetPhysicalDeviceSurfaceFormatsKHR)      \
    X(vkGetPhysicalDeviceSurfacePresentModesKHR)

#define RUNNER_VULKAN_SWAPCHAIN_FUNCTIONS(X) \
    X(vkCreateSwapchainKHR)                  \
    X(vkDestroySwapchainKHR)                 \
    X(vkGetSwapchainImagesKHR)               \
    X(vkAcquireNextImageKHR)                 \
    X(vkQueuePresentKHR)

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

// Device functions of extensions the renderer requires, which Vulkan 1.2 and 1.3 made
// core: a member under the core name, loaded under the extension's.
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

// Device functions of extensions the renderer uses where the device has them.
#define RUNNER_VULKAN_PUSH_DESCRIPTOR_FUNCTIONS(X) \
    X(vkCmdPushDescriptorSetKHR)

namespace runner::render
{
    // The system's Vulkan loader and the functions loaded from it. The members keep the
    // Vulkan names.
    class VulkanLoader
    {
    public:
        // Fails with nullptr where the system has no Vulkan loader.
        static std::unique_ptr<VulkanLoader> load();

        ~VulkanLoader();
        VulkanLoader(const VulkanLoader&) = delete;
        VulkanLoader& operator=(const VulkanLoader&) = delete;

        // Each fails where a function the renderer needs is missing.
        bool loadInstanceFunctions(VkInstance instance);
        void loadDebugFunctions(VkInstance instance);
        bool loadDeviceFunctions(VkDevice device);
        bool loadSurfaceFunctions(VkInstance instance);
        bool loadSwapchainFunctions(VkDevice device);
        bool loadPushDescriptorFunctions(VkDevice device);

        PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr = nullptr;
#define RUNNER_VULKAN_MEMBER(name) PFN_##name name = nullptr;
        RUNNER_VULKAN_GLOBAL_FUNCTIONS(RUNNER_VULKAN_MEMBER)
        RUNNER_VULKAN_INSTANCE_FUNCTIONS(RUNNER_VULKAN_MEMBER)
        RUNNER_VULKAN_DEBUG_FUNCTIONS(RUNNER_VULKAN_MEMBER)
        RUNNER_VULKAN_DEVICE_FUNCTIONS(RUNNER_VULKAN_MEMBER)
#define RUNNER_VULKAN_EXTENSION_MEMBER(name, suffix) PFN_##name name = nullptr;
        RUNNER_VULKAN_EXTENSION_DEVICE_FUNCTIONS(RUNNER_VULKAN_EXTENSION_MEMBER)
#undef RUNNER_VULKAN_EXTENSION_MEMBER
        RUNNER_VULKAN_SURFACE_FUNCTIONS(RUNNER_VULKAN_MEMBER)
        RUNNER_VULKAN_SWAPCHAIN_FUNCTIONS(RUNNER_VULKAN_MEMBER)
        RUNNER_VULKAN_PUSH_DESCRIPTOR_FUNCTIONS(RUNNER_VULKAN_MEMBER)
#undef RUNNER_VULKAN_MEMBER

    private:
        explicit VulkanLoader(platform::SharedLibrary library) noexcept;

        platform::SharedLibrary m_Library;
    };
}
