#include "render/vulkan/VulkanRenderer.hpp"

#include "Log.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <format>
#include <limits>
#include <optional>
#include <string_view>
#include <utility>

namespace runner::render
{
    namespace
    {
        constexpr std::uint32_t RequiredVersion = VK_API_VERSION_1_1;
        // What the renderer uses beyond Vulkan 1.1 comes from extensions that 1.2 and 1.3
        // made core, so that drivers short of those versions run it: dynamic rendering,
        // with the extensions it needs on 1.1, synchronization2, timeline semaphores, and
        // the extended dynamic state draws set.
        constexpr std::array RequiredExtensions{
            VK_KHR_CREATE_RENDERPASS_2_EXTENSION_NAME,
            VK_KHR_DEPTH_STENCIL_RESOLVE_EXTENSION_NAME,
            VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME,
            VK_KHR_SYNCHRONIZATION_2_EXTENSION_NAME,
            VK_KHR_TIMELINE_SEMAPHORE_EXTENSION_NAME,
            VK_EXT_EXTENDED_DYNAMIC_STATE_EXTENSION_NAME,
            VK_EXT_EXTENDED_DYNAMIC_STATE_2_EXTENSION_NAME,
        };

        // The features of the required extensions, chained for a query or for the device.
        struct RequiredFeatures
        {
            VkPhysicalDeviceDynamicRenderingFeaturesKHR DynamicRendering{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR };
            VkPhysicalDeviceSynchronization2FeaturesKHR Synchronization2{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES_KHR };
            VkPhysicalDeviceTimelineSemaphoreFeaturesKHR TimelineSemaphore{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES_KHR };
            VkPhysicalDeviceExtendedDynamicStateFeaturesEXT DynamicState{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_FEATURES_EXT };
            VkPhysicalDeviceExtendedDynamicState2FeaturesEXT DynamicState2{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_2_FEATURES_EXT };

            RequiredFeatures(const RequiredFeatures&) = delete;
            RequiredFeatures& operator=(const RequiredFeatures&) = delete;

            // All set, for the device, or all clear, for a query.
            explicit RequiredFeatures(bool enabled) noexcept
            {
                const VkBool32 value = enabled ? VK_TRUE : VK_FALSE;
                DynamicRendering.dynamicRendering = value;
                Synchronization2.synchronization2 = value;
                TimelineSemaphore.timelineSemaphore = value;
                DynamicState.extendedDynamicState = value;
                DynamicState2.extendedDynamicState2 = value;
                DynamicRendering.pNext = &Synchronization2;
                Synchronization2.pNext = &TimelineSemaphore;
                TimelineSemaphore.pNext = &DynamicState;
                DynamicState.pNext = &DynamicState2;
            }

            void* chain(void* next) noexcept
            {
                DynamicState2.pNext = next;
                return &DynamicRendering;
            }

            bool all() const noexcept
            {
                return DynamicRendering.dynamicRendering && Synchronization2.synchronization2 && TimelineSemaphore.timelineSemaphore && DynamicState.extendedDynamicState && DynamicState2.extendedDynamicState2;
            }
        };

        constexpr const char* ValidationLayer = "VK_LAYER_KHRONOS_validation";

        // Validation is for development runs: RUNNER_VULKAN_VALIDATION=1.
        bool validationRequested()
        {
            const char* value = std::getenv("RUNNER_VULKAN_VALIDATION");
            return value && std::string_view(value) == "1";
        }

        VKAPI_ATTR VkBool32 VKAPI_CALL debugMessage(VkDebugUtilsMessageSeverityFlagBitsEXT, VkDebugUtilsMessageTypeFlagsEXT, const VkDebugUtilsMessengerCallbackDataEXT* data, void*)
        {
            logLine("vulkan: {}", data->pMessage);
            return VK_FALSE;
        }

        VkImageAspectFlags aspects(Format format)
        {
            if (format == Format::Depth24Stencil8)
            {
                return VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
            }
            return format == Format::Depth16 ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
        }

        int deviceRank(VkPhysicalDeviceType type)
        {
            switch (type)
            {
            case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:
                return 4;
            case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:
                return 3;
            case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:
                return 2;
            case VK_PHYSICAL_DEVICE_TYPE_CPU:
                return 1;
            default:
                return 0;
            }
        }

        // The pipeline stages and accesses that use an image in a layout, for barriers.
        struct LayoutUse
        {
            VkPipelineStageFlags2 Stages;
            VkAccessFlags2 Access;
        };

        LayoutUse layoutUse(VkImageLayout layout)
        {
            switch (layout)
            {
            case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
                return { VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT };
            case VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:
                return { VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT };
            case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:
                return { VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT };
            case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:
                return { VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT };
            case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:
                return { VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT };
            default:
                return { VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE };
            }
        }
    }

    VkFormat VulkanRenderer::vulkanFormat(Format format) const
    {
        switch (format)
        {
        case Format::BGRA8:
            return VK_FORMAT_B8G8R8A8_UNORM;
        case Format::Depth24Stencil8:
            return m_DepthStencilFormat;
        case Format::Depth16:
            return VK_FORMAT_D16_UNORM;
        case Format::BC1:
            return VK_FORMAT_BC1_RGBA_UNORM_BLOCK;
        case Format::BC2:
            return VK_FORMAT_BC2_UNORM_BLOCK;
        case Format::BC3:
            return VK_FORMAT_BC3_UNORM_BLOCK;
        case Format::RGB10A2:
            return VK_FORMAT_A2B10G10R10_UNORM_PACK32;
        case Format::Unknown:
            break;
        }
        return VK_FORMAT_UNDEFINED;
    }

    std::unique_ptr<VulkanRenderer> VulkanRenderer::create(platform::Window* window, bool paced, std::string& failure)
    {
        auto vulkan = VulkanLoader::load();
        if (!vulkan)
        {
            failure = "no Vulkan loader";
            return nullptr;
        }
        std::unique_ptr<VulkanRenderer> renderer(new VulkanRenderer(std::move(vulkan), window, paced));
        if (!renderer->initialize(failure))
        {
            return nullptr;
        }
        return renderer;
    }

    VulkanRenderer::VulkanRenderer(std::unique_ptr<VulkanLoader> vulkan, platform::Window* window, bool paced) :
        m_Vulkan(std::move(vulkan)),
        m_Window(window),
        m_Paced(paced)
    {
        m_Capabilities.Backend = BackendKind::Vulkan;
    }

    VulkanRenderer::~VulkanRenderer()
    {
        const VulkanLoader& vk = *m_Vulkan;
        if (m_Device)
        {
            vk.vkDeviceWaitIdle(m_Device);
            // Its workers stop, and its pipelines go, before the shaders they use.
            m_Pipelines.reset();
            destroySwapchain();
            for (auto& [handle, target] : m_Targets)
            {
                destroyTargetResources(target);
            }
            for (auto& [handle, texture] : m_Textures)
            {
                destroyTextureResources(texture);
            }
            for (auto& [handle, buffer] : m_Buffers)
            {
                destroyBufferResources(buffer);
            }
            for (Deferred& deferred : m_Deferred)
            {
                deferred.Destroy();
            }
            for (auto& [handle, module] : m_Shaders)
            {
                vk.vkDestroyShaderModule(m_Device, module, nullptr);
            }
            for (auto& [description, sampler] : m_Samplers)
            {
                vk.vkDestroySampler(m_Device, sampler, nullptr);
            }
            if (m_PipelineLayout)
            {
                vk.vkDestroyPipelineLayout(m_Device, m_PipelineLayout, nullptr);
            }
            for (const VkDescriptorSetLayout layout : { m_SetLayout, m_UniformSetLayout })
            {
                if (layout)
                {
                    vk.vkDestroyDescriptorSetLayout(m_Device, layout, nullptr);
                }
            }
            for (FrameSlot& slot : m_Slots)
            {
                for (const StreamBlock& block : slot.Stream)
                {
                    vk.vkDestroyBuffer(m_Device, block.Buffer, nullptr);
                    vk.vkFreeMemory(m_Device, block.Memory, nullptr);
                }
                for (const VkDescriptorPool pool : slot.DescriptorPools)
                {
                    vk.vkDestroyDescriptorPool(m_Device, pool, nullptr);
                }
                if (slot.Pool)
                {
                    vk.vkDestroyCommandPool(m_Device, slot.Pool, nullptr);
                }
                if (slot.Acquired)
                {
                    vk.vkDestroySemaphore(m_Device, slot.Acquired, nullptr);
                }
            }
            if (m_Timeline)
            {
                vk.vkDestroySemaphore(m_Device, m_Timeline, nullptr);
            }
            vk.vkDestroyDevice(m_Device, nullptr);
        }
        if (m_Surface)
        {
            vk.vkDestroySurfaceKHR(m_Instance, m_Surface, nullptr);
        }
        if (m_Messenger)
        {
            vk.vkDestroyDebugUtilsMessengerEXT(m_Instance, m_Messenger, nullptr);
        }
        if (m_Instance)
        {
            vk.vkDestroyInstance(m_Instance, nullptr);
        }
    }

    bool VulkanRenderer::initialize(std::string& failure)
    {
        return createInstance(failure) && selectDevice(failure) && createDevice(failure) && createFrameSlots(failure) && createDrawResources(failure);
    }

    bool VulkanRenderer::createInstance(std::string& failure)
    {
        VulkanLoader& vk = *m_Vulkan;
        std::uint32_t version = 0;
        vk.vkEnumerateInstanceVersion(&version);
        if (version < RequiredVersion)
        {
            failure = std::format("the Vulkan loader is version {}.{}, 1.1 is needed", VK_API_VERSION_MAJOR(version), VK_API_VERSION_MINOR(version));
            return false;
        }

        std::vector<const char*> layers;
        std::vector<const char*> extensions;
        if (m_Window)
        {
            extensions = m_Window->vulkanInstanceExtensions();
            if (extensions.empty())
            {
                logLine("vulkan: no surface extensions, rendering offscreen");
                m_Window = nullptr;
            }
            else
            {
                // Colour spaces beyond sRGB, for HDR10 output, where the loader has them.
                std::uint32_t count = 0;
                vk.vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr);
                std::vector<VkExtensionProperties> available(count);
                vk.vkEnumerateInstanceExtensionProperties(nullptr, &count, available.data());
                m_ColourSpaces = std::ranges::any_of(available, [](const VkExtensionProperties& extension)
                {
                    return std::strcmp(extension.extensionName, VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME) == 0;
                });
                if (m_ColourSpaces)
                {
                    extensions.push_back(VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME);
                }
            }
        }
        if (validationRequested())
        {
            std::uint32_t count = 0;
            vk.vkEnumerateInstanceLayerProperties(&count, nullptr);
            std::vector<VkLayerProperties> available(count);
            vk.vkEnumerateInstanceLayerProperties(&count, available.data());
            const bool found = std::ranges::any_of(available, [](const VkLayerProperties& layer)
            {
                return std::strcmp(layer.layerName, ValidationLayer) == 0;
            });
            if (found)
            {
                layers.push_back(ValidationLayer);
                extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
            }
            else
            {
                logLine("vulkan: validation requested, {} not installed", ValidationLayer);
            }
        }

        const VkApplicationInfo application{
            .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
            .pApplicationName = "bRunner",
            .applicationVersion = VK_MAKE_API_VERSION(0, 0, 1, 0),
            .pEngineName = "bRunner",
            .engineVersion = VK_MAKE_API_VERSION(0, 0, 1, 0),
            .apiVersion = RequiredVersion,
        };
        const VkInstanceCreateInfo info{
            .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
            .pApplicationInfo = &application,
            .enabledLayerCount = static_cast<std::uint32_t>(layers.size()),
            .ppEnabledLayerNames = layers.data(),
            .enabledExtensionCount = static_cast<std::uint32_t>(extensions.size()),
            .ppEnabledExtensionNames = extensions.data(),
        };
        if (const VkResult result = vk.vkCreateInstance(&info, nullptr, &m_Instance); result != VK_SUCCESS)
        {
            failure = std::format("vkCreateInstance failed with {}", static_cast<int>(result));
            return false;
        }
        if (!vk.loadInstanceFunctions(m_Instance))
        {
            failure = "the Vulkan loader lacks instance functions";
            return false;
        }
        if (m_Window)
        {
            if (vk.loadSurfaceFunctions(m_Instance))
            {
                m_Surface = m_Window->createVulkanSurface(m_Instance);
            }
            if (!m_Surface)
            {
                logLine("vulkan: surface creation failed, rendering offscreen");
            }
        }
        if (!layers.empty())
        {
            vk.loadDebugFunctions(m_Instance);
            const VkDebugUtilsMessengerCreateInfoEXT messenger{
                .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
                .messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,
                .messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT,
                .pfnUserCallback = debugMessage,
            };
            if (vk.vkCreateDebugUtilsMessengerEXT)
            {
                vk.vkCreateDebugUtilsMessengerEXT(m_Instance, &messenger, nullptr, &m_Messenger);
            }
        }
        return true;
    }

    bool VulkanRenderer::selectDevice(std::string& failure)
    {
        const VulkanLoader& vk = *m_Vulkan;
        std::uint32_t count = 0;
        vk.vkEnumeratePhysicalDevices(m_Instance, &count, nullptr);
        std::vector<VkPhysicalDevice> devices(count);
        vk.vkEnumeratePhysicalDevices(m_Instance, &count, devices.data());

        int bestRank = -1;
        bool bestPresents = false;
        for (VkPhysicalDevice device : devices)
        {
            VkPhysicalDeviceProperties properties;
            vk.vkGetPhysicalDeviceProperties(device, &properties);
            if (properties.apiVersion < RequiredVersion || !deviceHasRequirements(device))
            {
                continue;
            }
            std::uint32_t familyCount = 0;
            vk.vkGetPhysicalDeviceQueueFamilyProperties(device, &familyCount, nullptr);
            std::vector<VkQueueFamilyProperties> families(familyCount);
            vk.vkGetPhysicalDeviceQueueFamilyProperties(device, &familyCount, families.data());
            // A graphics queue that can present to the window, or else any graphics queue.
            std::optional<std::uint32_t> family;
            bool presents = false;
            for (std::uint32_t i = 0; i < familyCount && !presents; i++)
            {
                if ((families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) == 0)
                {
                    continue;
                }
                presents = deviceCanPresent(device, i);
                if (presents || !family)
                {
                    family = i;
                }
            }
            if (!family)
            {
                continue;
            }
            // Presenting outranks the kind of device: a window nothing reaches is worse
            // than a slower GPU.
            const int rank = deviceRank(properties.deviceType) + (presents ? 8 : 0);
            if (rank > bestRank)
            {
                bestRank = rank;
                bestPresents = presents;
                m_PhysicalDevice = device;
                m_QueueFamily = *family;
                m_Capabilities.DeviceName = properties.deviceName;
                m_Capabilities.MaxTargetSize = properties.limits.maxImageDimension2D;
            }
        }
        if (!m_PhysicalDevice)
        {
            failure = "no Vulkan 1.1 device with the required extensions and a graphics queue";
            return false;
        }
        vk.vkGetPhysicalDeviceMemoryProperties(m_PhysicalDevice, &m_MemoryProperties);
        VkPhysicalDeviceProperties properties;
        vk.vkGetPhysicalDeviceProperties(m_PhysicalDevice, &properties);
        m_UniformAlignment = std::max<VkDeviceSize>(properties.limits.minUniformBufferOffsetAlignment, 16);

        // Depth with stencil: 24-bit depth as the console's, or else 32-bit, which every
        // device has one of.
        for (const VkFormat format : { VK_FORMAT_D24_UNORM_S8_UINT, VK_FORMAT_D32_SFLOAT_S8_UINT })
        {
            VkFormatProperties support;
            vk.vkGetPhysicalDeviceFormatProperties(m_PhysicalDevice, format, &support);
            const VkFormatFeatureFlags needed = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
            if ((support.optimalTilingFeatures & needed) == needed)
            {
                m_DepthStencilFormat = format;
                break;
            }
        }
        if (m_DepthStencilFormat == VK_FORMAT_UNDEFINED)
        {
            failure = "the device has no sampled depth and stencil format";
            return false;
        }
        if (m_Surface && !bestPresents)
        {
            logLine("vulkan: {} cannot present, rendering offscreen", m_Capabilities.DeviceName);
            vk.vkDestroySurfaceKHR(m_Instance, m_Surface, nullptr);
            m_Surface = VK_NULL_HANDLE;
        }
        return true;
    }

    bool VulkanRenderer::deviceHasRequirements(VkPhysicalDevice device) const
    {
        const VulkanLoader& vk = *m_Vulkan;
        std::uint32_t count = 0;
        vk.vkEnumerateDeviceExtensionProperties(device, nullptr, &count, nullptr);
        std::vector<VkExtensionProperties> extensions(count);
        vk.vkEnumerateDeviceExtensionProperties(device, nullptr, &count, extensions.data());
        const bool offered = std::ranges::all_of(RequiredExtensions, [&](const char* name)
        {
            return std::ranges::any_of(extensions, [&](const VkExtensionProperties& extension)
            {
                return std::strcmp(extension.extensionName, name) == 0;
            });
        });
        if (!offered)
        {
            return false;
        }
        RequiredFeatures features(false);
        VkPhysicalDeviceFeatures2 query{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = features.chain(nullptr) };
        vk.vkGetPhysicalDeviceFeatures2(device, &query);
        return features.all();
    }

    bool VulkanRenderer::deviceLinksQuickly(VkPhysicalDevice device) const
    {
        const VulkanLoader& vk = *m_Vulkan;
        std::uint32_t count = 0;
        vk.vkEnumerateDeviceExtensionProperties(device, nullptr, &count, nullptr);
        std::vector<VkExtensionProperties> extensions(count);
        vk.vkEnumerateDeviceExtensionProperties(device, nullptr, &count, extensions.data());
        const auto offered = [&](const char* name)
        {
            return std::ranges::any_of(extensions, [&](const VkExtensionProperties& extension)
            {
                return std::strcmp(extension.extensionName, name) == 0;
            });
        };
        if (!offered(VK_KHR_PIPELINE_LIBRARY_EXTENSION_NAME) || !offered(VK_EXT_GRAPHICS_PIPELINE_LIBRARY_EXTENSION_NAME))
        {
            return false;
        }
        VkPhysicalDeviceGraphicsPipelineLibraryFeaturesEXT feature{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_GRAPHICS_PIPELINE_LIBRARY_FEATURES_EXT };
        VkPhysicalDeviceFeatures2 features{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &feature };
        vk.vkGetPhysicalDeviceFeatures2(device, &features);
        VkPhysicalDeviceGraphicsPipelineLibraryPropertiesEXT property{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_GRAPHICS_PIPELINE_LIBRARY_PROPERTIES_EXT };
        VkPhysicalDeviceProperties2 properties{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &property };
        vk.vkGetPhysicalDeviceProperties2(device, &properties);
        return feature.graphicsPipelineLibrary && property.graphicsPipelineLibraryFastLinking;
    }

    bool VulkanRenderer::devicePushesDescriptors(VkPhysicalDevice device) const
    {
        const VulkanLoader& vk = *m_Vulkan;
        std::uint32_t count = 0;
        vk.vkEnumerateDeviceExtensionProperties(device, nullptr, &count, nullptr);
        std::vector<VkExtensionProperties> extensions(count);
        vk.vkEnumerateDeviceExtensionProperties(device, nullptr, &count, extensions.data());
        const bool offered = std::ranges::any_of(extensions, [](const VkExtensionProperties& extension)
        {
            return std::strcmp(extension.extensionName, VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME) == 0;
        });
        if (!offered)
        {
            return false;
        }
        VkPhysicalDevicePushDescriptorPropertiesKHR property{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PUSH_DESCRIPTOR_PROPERTIES_KHR };
        VkPhysicalDeviceProperties2 properties{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &property };
        vk.vkGetPhysicalDeviceProperties2(device, &properties);
        return property.maxPushDescriptors >= binding::FirstTexture + binding::TextureSlots;
    }

    bool VulkanRenderer::deviceCanPresent(VkPhysicalDevice device, std::uint32_t family) const
    {
        const VulkanLoader& vk = *m_Vulkan;
        if (!m_Surface)
        {
            return false;
        }
        VkBool32 supported = VK_FALSE;
        if (vk.vkGetPhysicalDeviceSurfaceSupportKHR(device, family, m_Surface, &supported) != VK_SUCCESS || !supported)
        {
            return false;
        }
        std::uint32_t count = 0;
        vk.vkEnumerateDeviceExtensionProperties(device, nullptr, &count, nullptr);
        std::vector<VkExtensionProperties> extensions(count);
        vk.vkEnumerateDeviceExtensionProperties(device, nullptr, &count, extensions.data());
        return std::ranges::any_of(extensions, [](const VkExtensionProperties& extension)
        {
            return std::strcmp(extension.extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME) == 0;
        });
    }

    bool VulkanRenderer::createDevice(std::string& failure)
    {
        VulkanLoader& vk = *m_Vulkan;
        // The required extensions' features, which selectDevice checked the device has.
        RequiredFeatures required(true);
        // Block-compressed textures and depth clamping are used where the device has them.
        VkPhysicalDeviceFeatures2 available{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2 };
        vk.vkGetPhysicalDeviceFeatures2(m_PhysicalDevice, &available);
        m_Capabilities.BlockCompression = available.features.textureCompressionBC == VK_TRUE;
        m_Capabilities.DepthClamp = available.features.depthClamp == VK_TRUE;
        m_Capabilities.Buffers = true;
        // Fallback shaders stand in for pipelines still being built where the device links
        // pipelines from libraries quickly; elsewhere draws wait for their pipelines.
        // RUNNER_FALLBACK_SHADERS=0 turns them off.
        const char* fallbackSetting = std::getenv("RUNNER_FALLBACK_SHADERS");
        m_Capabilities.FallbackShaders = !(fallbackSetting && std::string_view(fallbackSetting) == "0") && deviceLinksQuickly(m_PhysicalDevice);
        m_FallbackAlways = m_Capabilities.FallbackShaders && fallbackSetting && std::string_view(fallbackSetting) == "always";
        // Draws push their descriptors where the device pushes as many as a draw has.
        const char* pushSetting = std::getenv("RUNNER_PUSH_DESCRIPTORS");
        m_PushDescriptors = !(pushSetting && std::string_view(pushSetting) == "0") && devicePushesDescriptors(m_PhysicalDevice);
        VkPhysicalDeviceGraphicsPipelineLibraryFeaturesEXT libraries{
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_GRAPHICS_PIPELINE_LIBRARY_FEATURES_EXT,
            .graphicsPipelineLibrary = VK_TRUE,
        };
        const VkPhysicalDeviceFeatures2 features{
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
            .pNext = required.chain(m_Capabilities.FallbackShaders ? &libraries : nullptr),
            .features = {
                .depthClamp = available.features.depthClamp,
                .textureCompressionBC = available.features.textureCompressionBC,
            },
        };
        const float priority = 1.0f;
        const VkDeviceQueueCreateInfo queue{
            .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
            .queueFamilyIndex = m_QueueFamily,
            .queueCount = 1,
            .pQueuePriorities = &priority,
        };
        std::vector<const char*> extensions(RequiredExtensions.begin(), RequiredExtensions.end());
        if (m_Surface)
        {
            extensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
        }
        if (m_Capabilities.FallbackShaders)
        {
            extensions.push_back(VK_KHR_PIPELINE_LIBRARY_EXTENSION_NAME);
            extensions.push_back(VK_EXT_GRAPHICS_PIPELINE_LIBRARY_EXTENSION_NAME);
        }
        if (m_PushDescriptors)
        {
            extensions.push_back(VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME);
        }
        const VkDeviceCreateInfo info{
            .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
            .pNext = &features,
            .queueCreateInfoCount = 1,
            .pQueueCreateInfos = &queue,
            .enabledExtensionCount = static_cast<std::uint32_t>(extensions.size()),
            .ppEnabledExtensionNames = extensions.data(),
        };
        if (const VkResult result = vk.vkCreateDevice(m_PhysicalDevice, &info, nullptr, &m_Device); result != VK_SUCCESS)
        {
            failure = std::format("vkCreateDevice failed with {}", static_cast<int>(result));
            return false;
        }
        if (!vk.loadDeviceFunctions(m_Device))
        {
            failure = "the Vulkan driver lacks device functions";
            return false;
        }
        if (m_Surface && !vk.loadSwapchainFunctions(m_Device))
        {
            logLine("vulkan: swapchain functions missing, rendering offscreen");
            vk.vkDestroySurfaceKHR(m_Instance, m_Surface, nullptr);
            m_Surface = VK_NULL_HANDLE;
        }
        if (m_PushDescriptors && !vk.loadPushDescriptorFunctions(m_Device))
        {
            m_PushDescriptors = false;
        }
        vk.vkGetDeviceQueue(m_Device, m_QueueFamily, 0, &m_Queue);
        findHDRFormat();
        return true;
    }

    bool VulkanRenderer::createFrameSlots(std::string& failure)
    {
        const VulkanLoader& vk = *m_Vulkan;
        const VkSemaphoreTypeCreateInfo timeline{
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO,
            .semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE,
            .initialValue = 0,
        };
        const VkSemaphoreCreateInfo semaphore{ .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, .pNext = &timeline };
        if (vk.vkCreateSemaphore(m_Device, &semaphore, nullptr, &m_Timeline) != VK_SUCCESS)
        {
            failure = "creating the frame timeline failed";
            return false;
        }
        for (FrameSlot& slot : m_Slots)
        {
            const VkCommandPoolCreateInfo pool{
                .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                .flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT,
                .queueFamilyIndex = m_QueueFamily,
            };
            if (vk.vkCreateCommandPool(m_Device, &pool, nullptr, &slot.Pool) != VK_SUCCESS)
            {
                failure = "creating a command pool failed";
                return false;
            }
            const VkCommandBufferAllocateInfo allocate{
                .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                .commandPool = slot.Pool,
                .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
                .commandBufferCount = 2,
            };
            std::array<VkCommandBuffer, 2> buffers{};
            if (vk.vkAllocateCommandBuffers(m_Device, &allocate, buffers.data()) != VK_SUCCESS)
            {
                failure = "allocating a command buffer failed";
                return false;
            }
            slot.Commands = buffers[0];
            slot.Uploads = buffers[1];
            const VkSemaphoreCreateInfo binary{ .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
            if (m_Surface && vk.vkCreateSemaphore(m_Device, &binary, nullptr, &slot.Acquired) != VK_SUCCESS)
            {
                failure = "creating a semaphore failed";
                return false;
            }
        }
        return true;
    }

    std::uint32_t VulkanRenderer::memoryType(std::uint32_t allowed, VkMemoryPropertyFlags wanted) const
    {
        for (std::uint32_t i = 0; i < m_MemoryProperties.memoryTypeCount; i++)
        {
            if ((allowed & (1u << i)) && (m_MemoryProperties.memoryTypes[i].propertyFlags & wanted) == wanted)
            {
                return i;
            }
        }
        return std::numeric_limits<std::uint32_t>::max();
    }

    void VulkanRenderer::fail(const char* operation, VkResult result)
    {
        if (!m_Lost)
        {
            logLine("vulkan: {} failed: {}; rendering stopped", operation, static_cast<int>(result));
        }
        m_Lost = true;
    }

    void VulkanRenderer::loseSurface()
    {
        const VulkanLoader& vk = *m_Vulkan;
        logLine("vulkan: surface lost, waiting for the window");
        vk.vkDeviceWaitIdle(m_Device);
        destroySwapchain();
        vk.vkDestroySurfaceKHR(m_Instance, m_Surface, nullptr);
        m_Surface = VK_NULL_HANDLE;
        m_SurfaceLost = true;
    }

    bool VulkanRenderer::restoreSurface()
    {
        if (!m_SurfaceLost || !m_Window->hasSurface())
        {
            return false;
        }
        const VulkanLoader& vk = *m_Vulkan;
        m_Surface = m_Window->createVulkanSurface(m_Instance);
        VkBool32 supported = VK_FALSE;
        if (m_Surface && (vk.vkGetPhysicalDeviceSurfaceSupportKHR(m_PhysicalDevice, m_QueueFamily, m_Surface, &supported) != VK_SUCCESS || !supported))
        {
            vk.vkDestroySurfaceKHR(m_Instance, m_Surface, nullptr);
            m_Surface = VK_NULL_HANDLE;
        }
        if (!m_Surface)
        {
            return false;
        }
        logLine("vulkan: surface restored");
        m_SurfaceLost = false;
        m_SwapchainStale = true;
        return true;
    }

    void VulkanRenderer::createTarget(TargetHandle handle, const TargetDescription& description)
    {
        const VulkanLoader& vk = *m_Vulkan;
        const VkFormat format = vulkanFormat(description.PixelFormat);
        if (format == VK_FORMAT_UNDEFINED || m_Lost)
        {
            return;
        }
        const bool depth = isDepth(description.PixelFormat);
        Target target{ .Description = description };
        const VkImageCreateInfo image{
            .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
            .imageType = VK_IMAGE_TYPE_2D,
            .format = format,
            .extent = { description.Size.Width, description.Size.Height, 1 },
            .mipLevels = 1,
            .arrayLayers = 1,
            .samples = VK_SAMPLE_COUNT_1_BIT,
            .tiling = VK_IMAGE_TILING_OPTIMAL,
            .usage = static_cast<VkImageUsageFlags>((depth ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT),
            .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
            .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        };
        if (const VkResult result = vk.vkCreateImage(m_Device, &image, nullptr, &target.Image); result != VK_SUCCESS)
        {
            fail("vkCreateImage", result);
            return;
        }
        VkMemoryRequirements requirements;
        vk.vkGetImageMemoryRequirements(m_Device, target.Image, &requirements);
        std::uint32_t type = memoryType(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (type == std::numeric_limits<std::uint32_t>::max())
        {
            type = memoryType(requirements.memoryTypeBits, 0);
        }
        const VkMemoryAllocateInfo allocate{
            .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
            .allocationSize = requirements.size,
            .memoryTypeIndex = type,
        };
        if (const VkResult result = vk.vkAllocateMemory(m_Device, &allocate, nullptr, &target.Memory); result != VK_SUCCESS)
        {
            destroyTargetResources(target);
            fail("vkAllocateMemory", result);
            return;
        }
        vk.vkBindImageMemory(m_Device, target.Image, target.Memory, 0);
        const VkImageViewCreateInfo view{
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .image = target.Image,
            .viewType = VK_IMAGE_VIEW_TYPE_2D,
            .format = format,
            .subresourceRange = { aspects(description.PixelFormat), 0, 1, 0, 1 },
        };
        if (const VkResult result = vk.vkCreateImageView(m_Device, &view, nullptr, &target.View); result != VK_SUCCESS)
        {
            destroyTargetResources(target);
            fail("vkCreateImageView", result);
            return;
        }
        target.SampleView = target.View;
        if (description.PixelFormat == Format::Depth24Stencil8)
        {
            const VkImageViewCreateInfo depthView{
                .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                .image = target.Image,
                .viewType = VK_IMAGE_VIEW_TYPE_2D,
                .format = format,
                .subresourceRange = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1 },
            };
            if (const VkResult result = vk.vkCreateImageView(m_Device, &depthView, nullptr, &target.SampleView); result != VK_SUCCESS)
            {
                target.SampleView = VK_NULL_HANDLE;
                destroyTargetResources(target);
                fail("vkCreateImageView", result);
                return;
            }
        }
        m_Targets.insert_or_assign(handle.Value, target);
    }

    void VulkanRenderer::destroyTarget(TargetHandle handle)
    {
        const auto it = m_Targets.find(handle.Value);
        if (it == m_Targets.end())
        {
            return;
        }
        const TargetHandle copy = it->second.Copy;
        // The frame being recorded, and those in flight, may still use it.
        defer([this, target = it->second]() mutable
        {
            destroyTargetResources(target);
        });
        m_Targets.erase(it);
        if (copy)
        {
            destroyTarget(copy);
        }
    }

    void VulkanRenderer::destroyTargetResources(Target& target)
    {
        const VulkanLoader& vk = *m_Vulkan;
        if (target.SampleView && target.SampleView != target.View)
        {
            vk.vkDestroyImageView(m_Device, target.SampleView, nullptr);
        }
        if (target.View)
        {
            vk.vkDestroyImageView(m_Device, target.View, nullptr);
        }
        if (target.Image)
        {
            vk.vkDestroyImage(m_Device, target.Image, nullptr);
        }
        if (target.Memory)
        {
            vk.vkFreeMemory(m_Device, target.Memory, nullptr);
        }
        target = {};
    }

    void VulkanRenderer::defer(std::function<void()> destroy)
    {
        m_Deferred.push_back({ m_Submitted + 1, std::move(destroy) });
    }

    void VulkanRenderer::releaseFinished()
    {
        std::uint64_t finished = 0;
        m_Vulkan->vkGetSemaphoreCounterValue(m_Device, m_Timeline, &finished);
        std::erase_if(m_Deferred, [&](Deferred& deferred)
        {
            if (deferred.Completion > finished)
            {
                return false;
            }
            deferred.Destroy();
            return true;
        });
    }

    void VulkanRenderer::transition(Target& target, VkImageLayout layout)
    {
        // Every use waits for the one before, layout change or not, so that one pass's
        // writes are seen by the next pass into the same target.
        const LayoutUse before = layoutUse(target.Layout);
        const LayoutUse after = layoutUse(layout);
        const VkImageMemoryBarrier2 barrier{
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
            .srcStageMask = before.Stages,
            .srcAccessMask = before.Access,
            .dstStageMask = after.Stages,
            .dstAccessMask = after.Access,
            .oldLayout = target.Layout,
            .newLayout = layout,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = target.Image,
            .subresourceRange = { aspects(target.Description.PixelFormat), 0, 1, 0, 1 },
        };
        const VkDependencyInfo dependency{
            .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
            .imageMemoryBarrierCount = 1,
            .pImageMemoryBarriers = &barrier,
        };
        m_Vulkan->vkCmdPipelineBarrier2(m_Frame->Commands, &dependency);
        target.Layout = layout;
    }

    void VulkanRenderer::transition(VkCommandBuffer commands, VkImage image, VkImageSubresourceRange range, VkImageLayout from, VkImageLayout to)
    {
        const LayoutUse before = layoutUse(from);
        const LayoutUse after = layoutUse(to);
        const VkImageMemoryBarrier2 barrier{
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
            .srcStageMask = before.Stages,
            .srcAccessMask = before.Access,
            .dstStageMask = after.Stages,
            .dstAccessMask = after.Access,
            .oldLayout = from,
            .newLayout = to,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = image,
            .subresourceRange = range,
        };
        const VkDependencyInfo dependency{
            .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
            .imageMemoryBarrierCount = 1,
            .pImageMemoryBarriers = &barrier,
        };
        m_Vulkan->vkCmdPipelineBarrier2(commands, &dependency);
    }

    void VulkanRenderer::beginFrame(const FrameInfo&)
    {
        ensureFrame();
    }

    bool VulkanRenderer::ensureFrame()
    {
        if (m_Lost)
        {
            return false;
        }
        if (m_Frame)
        {
            return true;
        }
        const VulkanLoader& vk = *m_Vulkan;
        FrameSlot& slot = m_Slots[frameIndex() % FramesInFlight];
        if (slot.Completion)
        {
            const VkSemaphoreWaitInfo wait{
                .sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO,
                .semaphoreCount = 1,
                .pSemaphores = &m_Timeline,
                .pValues = &slot.Completion,
            };
            if (const VkResult result = vk.vkWaitSemaphores(m_Device, &wait, std::numeric_limits<std::uint64_t>::max()); result != VK_SUCCESS)
            {
                fail("vkWaitSemaphores", result);
                return false;
            }
        }
        m_Frame = &slot;
        releaseFinished();
        vk.vkResetCommandPool(m_Device, slot.Pool, 0);
        slot.UploadsBegun = false;
        slot.StreamBlockIndex = 0;
        slot.StreamUsed = 0;
        for (const VkDescriptorPool pool : slot.DescriptorPools)
        {
            vk.vkResetDescriptorPool(m_Device, pool, 0);
        }
        slot.DescriptorPoolIndex = 0;
        slot.DescriptorSets.clear();
        slot.UniformSets.clear();
        m_BoundPipeline = VK_NULL_HANDLE;
        m_Pushed.reset();
        m_BoundTextureSet = VK_NULL_HANDLE;
        m_LastUniformKey = {};
        m_LastUniformSet = VK_NULL_HANDLE;
        m_BoundUniformSet = VK_NULL_HANDLE;
        m_VertexUniforms = {};
        m_FragmentUniforms = {};
        const VkCommandBufferBeginInfo begin{
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
            .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
        };
        if (const VkResult result = vk.vkBeginCommandBuffer(slot.Commands, &begin); result != VK_SUCCESS)
        {
            fail("vkBeginCommandBuffer", result);
            return false;
        }
        return true;
    }

    void VulkanRenderer::beginPass(const PassInfo& pass)
    {
        if (m_Lost || !m_Frame)
        {
            return;
        }
        m_Pass = pass;
        beginRendering();
    }

    void VulkanRenderer::beginRendering()
    {
        VkRenderingAttachmentInfo color{ .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
        VkRenderingAttachmentInfo depth{ .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
        bool hasColor = false;
        bool hasDepth = false;
        bool hasStencil = false;
        if (const auto it = m_Targets.find(m_Pass->Color.Value); it != m_Targets.end())
        {
            transition(it->second, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            color.imageView = it->second.View;
            color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            color.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
            color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            hasColor = true;
        }
        if (const auto it = m_Targets.find(m_Pass->Depth.Value); it != m_Targets.end())
        {
            transition(it->second, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
            depth.imageView = it->second.View;
            depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
            depth.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
            depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            hasDepth = true;
            hasStencil = it->second.Description.PixelFormat == Format::Depth24Stencil8;
        }
        const VkRenderingInfo rendering{
            .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
            .renderArea = { { 0, 0 }, { m_Pass->Size.Width, m_Pass->Size.Height } },
            .layerCount = 1,
            .colorAttachmentCount = hasColor ? 1u : 0u,
            .pColorAttachments = hasColor ? &color : nullptr,
            .pDepthAttachment = hasDepth ? &depth : nullptr,
            .pStencilAttachment = hasStencil ? &depth : nullptr,
        };
        m_Vulkan->vkCmdBeginRendering(m_Frame->Commands, &rendering);
        m_Rendering = true;
    }

    void VulkanRenderer::suspendRendering()
    {
        if (m_Rendering)
        {
            m_Vulkan->vkCmdEndRendering(m_Frame->Commands);
            m_Rendering = false;
        }
    }

    void VulkanRenderer::resumeRendering()
    {
        if (m_Pass && !m_Rendering)
        {
            beginRendering();
        }
    }

    VulkanRenderer::Target* VulkanRenderer::copyOf(Target& target)
    {
        if (!target.Copy)
        {
            target.Copy = TargetHandle{ m_NextInternal++ };
            createTarget(target.Copy, target.Description);
        }
        const auto it = m_Targets.find(target.Copy.Value);
        if (it == m_Targets.end())
        {
            return nullptr;
        }
        Target& copy = it->second;
        suspendRendering();
        transition(target, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        transition(copy, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        const VkImageSubresourceLayers layers{ aspects(target.Description.PixelFormat), 0, 0, 1 };
        const VkImageCopy region{
            .srcSubresource = layers,
            .dstSubresource = layers,
            .extent = { target.Description.Size.Width, target.Description.Size.Height, 1 },
        };
        m_Vulkan->vkCmdCopyImage(m_Frame->Commands, target.Image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, copy.Image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        transition(copy, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        return &copy;
    }

    void VulkanRenderer::clear(const PassInfo& pass, const ClearValues& values)
    {
        if (m_Lost || !m_Frame || !m_Rendering)
        {
            return;
        }
        std::array<VkClearAttachment, 2> attachments{};
        std::uint32_t count = 0;
        if (values.Color && pass.Color && m_Targets.contains(pass.Color.Value))
        {
            VkClearAttachment& color = attachments[count++];
            color.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            color.colorAttachment = 0;
            std::copy(std::begin(values.ColorValue), std::end(values.ColorValue), color.clearValue.color.float32);
        }
        if ((values.Depth || values.Stencil) && pass.Depth)
        {
            const auto it = m_Targets.find(pass.Depth.Value);
            if (it != m_Targets.end())
            {
                const bool stencil = values.Stencil && it->second.Description.PixelFormat == Format::Depth24Stencil8;
                VkClearAttachment& depth = attachments[count];
                depth.aspectMask = (values.Depth ? VK_IMAGE_ASPECT_DEPTH_BIT : 0) | (stencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0);
                depth.clearValue.depthStencil = { values.DepthValue, values.StencilValue };
                count += depth.aspectMask != 0;
            }
        }
        // Clear rectangles must lie inside the render area.
        const std::int64_t left = std::max<std::int64_t>(values.Area.X, 0);
        const std::int64_t top = std::max<std::int64_t>(values.Area.Y, 0);
        const std::int64_t right = std::min<std::int64_t>(std::int64_t(values.Area.X) + values.Area.Width, pass.Size.Width);
        const std::int64_t bottom = std::min<std::int64_t>(std::int64_t(values.Area.Y) + values.Area.Height, pass.Size.Height);
        if (count == 0 || right <= left || bottom <= top)
        {
            return;
        }
        const VkClearRect rect{
            .rect = { { static_cast<std::int32_t>(left), static_cast<std::int32_t>(top) }, { static_cast<std::uint32_t>(right - left), static_cast<std::uint32_t>(bottom - top) } },
            .baseArrayLayer = 0,
            .layerCount = 1,
        };
        m_Vulkan->vkCmdClearAttachments(m_Frame->Commands, count, attachments.data(), 1, &rect);
    }

    void VulkanRenderer::endPass(const PassInfo&)
    {
        if (m_Lost || !m_Frame)
        {
            return;
        }
        suspendRendering();
        m_Pass.reset();
    }

    void VulkanRenderer::findHDRFormat()
    {
        const VulkanLoader& vk = *m_Vulkan;
        if (!m_Surface || !m_ColourSpaces)
        {
            return;
        }
        std::uint32_t count = 0;
        vk.vkGetPhysicalDeviceSurfaceFormatsKHR(m_PhysicalDevice, m_Surface, &count, nullptr);
        std::vector<VkSurfaceFormatKHR> formats(count);
        vk.vkGetPhysicalDeviceSurfaceFormatsKHR(m_PhysicalDevice, m_Surface, &count, formats.data());
        // Frames are encoded into an RGB10A2 target and blitted, so either order of the
        // channels shows them.
        for (const VkFormat wanted : { VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_FORMAT_A2R10G10B10_UNORM_PACK32 })
        {
            if (std::ranges::any_of(formats, [&](const VkSurfaceFormatKHR& format)
            {
                return format.format == wanted && format.colorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT;
            }))
            {
                m_HDRFormat = wanted;
                m_Capabilities.HDROutput = true;
                logLine("vulkan: HDR10 available");
                return;
            }
        }
    }

    bool VulkanRenderer::updateSwapchain()
    {
        const VulkanLoader& vk = *m_Vulkan;
        const platform::PixelSize window = m_Window->pixelSize();
        if (window.Width == 0 || window.Height == 0)
        {
            return false;
        }
        if (m_Swapchain && !m_SwapchainStale && window.Width == m_SwapchainExtent.width && window.Height == m_SwapchainExtent.height)
        {
            return true;
        }
        VkSurfaceCapabilitiesKHR capabilities;
        if (vk.vkGetPhysicalDeviceSurfaceCapabilitiesKHR(m_PhysicalDevice, m_Surface, &capabilities) != VK_SUCCESS || (capabilities.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT) == 0)
        {
            return false;
        }
        // Images are blitted to, which cannot rotate them: where the display is turned from
        // its panel, as a phone's is in landscape, they are made as the window is, and the
        // system turns them as it shows them.
        const VkSurfaceTransformFlagBitsKHR transform = (capabilities.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR) ? VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR : capabilities.currentTransform;
        VkExtent2D extent = capabilities.currentExtent;
        if (extent.width == std::numeric_limits<std::uint32_t>::max())
        {
            extent.width = std::clamp(window.Width, capabilities.minImageExtent.width, capabilities.maxImageExtent.width);
            extent.height = std::clamp(window.Height, capabilities.minImageExtent.height, capabilities.maxImageExtent.height);
        }
        else if ((extent.width > extent.height) != (window.Width > window.Height) && extent.width != extent.height)
        {
            // A current extent given as the panel is turned, not as the window is.
            std::swap(extent.width, extent.height);
        }
        if (extent.width == 0 || extent.height == 0)
        {
            return false;
        }
        if (m_SwapchainFormat == VK_FORMAT_UNDEFINED)
        {
            std::uint32_t count = 0;
            vk.vkGetPhysicalDeviceSurfaceFormatsKHR(m_PhysicalDevice, m_Surface, &count, nullptr);
            std::vector<VkSurfaceFormatKHR> formats(count);
            vk.vkGetPhysicalDeviceSurfaceFormatsKHR(m_PhysicalDevice, m_Surface, &count, formats.data());
            // The title's image is already in display encoding, so a UNORM image shows
            // it as the console would; both of these can be blitted to on every device.
            for (const VkFormat wanted : { VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM })
            {
                if (std::ranges::any_of(formats, [&](const VkSurfaceFormatKHR& format)
                {
                    return format.format == wanted && format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
                }))
                {
                    m_SwapchainFormat = wanted;
                    break;
                }
            }
            if (m_SwapchainFormat == VK_FORMAT_UNDEFINED)
            {
                logLine("vulkan: no 8-bit UNORM surface format, rendering offscreen");
                vk.vkDeviceWaitIdle(m_Device);
                destroySwapchain();
                vk.vkDestroySurfaceKHR(m_Instance, m_Surface, nullptr);
                m_Surface = VK_NULL_HANDLE;
                return false;
            }
        }

        // FIFO is the one mode every device has, and paces frames to the display; unpaced,
        // frames are shown at once where the device can, or else replace the one waiting.
        VkPresentModeKHR presentMode = VK_PRESENT_MODE_FIFO_KHR;
        if (!m_Paced)
        {
            std::uint32_t count = 0;
            vk.vkGetPhysicalDeviceSurfacePresentModesKHR(m_PhysicalDevice, m_Surface, &count, nullptr);
            std::vector<VkPresentModeKHR> modes(count);
            vk.vkGetPhysicalDeviceSurfacePresentModesKHR(m_PhysicalDevice, m_Surface, &count, modes.data());
            for (const VkPresentModeKHR wanted : { VK_PRESENT_MODE_IMMEDIATE_KHR, VK_PRESENT_MODE_MAILBOX_KHR })
            {
                if (std::ranges::contains(modes, wanted))
                {
                    presentMode = wanted;
                    break;
                }
            }
        }
        if (presentMode != m_PresentMode)
        {
            logLine("vulkan: present mode {1} ({0})", presentMode == VK_PRESENT_MODE_FIFO_KHR ? "vsync" : "unpaced", static_cast<int>(presentMode));
            m_PresentMode = presentMode;
        }
        const VkSwapchainKHR old = m_Swapchain;
        const std::uint32_t imageCount = capabilities.maxImageCount ? std::min(capabilities.minImageCount + 1, capabilities.maxImageCount) : capabilities.minImageCount + 1;
        const VkSwapchainCreateInfoKHR info{
            .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
            .surface = m_Surface,
            .minImageCount = imageCount,
            .imageFormat = m_HDR10 ? m_HDRFormat : m_SwapchainFormat,
            .imageColorSpace = m_HDR10 ? VK_COLOR_SPACE_HDR10_ST2084_EXT : VK_COLOR_SPACE_SRGB_NONLINEAR_KHR,
            .imageExtent = extent,
            .imageArrayLayers = 1,
            .imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT,
            .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
            .preTransform = transform,
            .compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
            .presentMode = m_PresentMode,
            .clipped = VK_TRUE,
            .oldSwapchain = old,
        };
        // Recreating is rare: wait until nothing uses the old images or semaphores.
        vk.vkDeviceWaitIdle(m_Device);
        VkSwapchainKHR swapchain = VK_NULL_HANDLE;
        const VkResult result = vk.vkCreateSwapchainKHR(m_Device, &info, nullptr, &swapchain);
        destroySwapchain();
        if (result != VK_SUCCESS)
        {
            logLine("vulkan: vkCreateSwapchainKHR failed: {}", static_cast<int>(result));
            return false;
        }
        m_Swapchain = swapchain;
        m_SwapchainExtent = extent;
        m_SwapchainStale = false;
        std::uint32_t count = 0;
        vk.vkGetSwapchainImagesKHR(m_Device, m_Swapchain, &count, nullptr);
        std::vector<VkImage> images(count);
        vk.vkGetSwapchainImagesKHR(m_Device, m_Swapchain, &count, images.data());
        const VkSemaphoreCreateInfo binary{ .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
        for (const VkImage image : images)
        {
            SwapchainImage entry{ .Image = image };
            vk.vkCreateSemaphore(m_Device, &binary, nullptr, &entry.Rendered);
            m_SwapchainImages.push_back(entry);
        }
        return true;
    }

    void VulkanRenderer::destroySwapchain()
    {
        const VulkanLoader& vk = *m_Vulkan;
        for (const SwapchainImage& image : m_SwapchainImages)
        {
            vk.vkDestroySemaphore(m_Device, image.Rendered, nullptr);
        }
        m_SwapchainImages.clear();
        if (m_Swapchain)
        {
            vk.vkDestroySwapchainKHR(m_Device, m_Swapchain, nullptr);
            m_Swapchain = VK_NULL_HANDLE;
        }
    }

    void VulkanRenderer::recordPresentation(Target* source, float aspect, const SwapchainImage& image)
    {
        const VulkanLoader& vk = *m_Vulkan;
        VkCommandBuffer commands = m_Frame->Commands;
        const VkImageSubresourceRange color{ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        auto barrier = [&](VkImageLayout from, VkImageLayout to, VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess, VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess)
        {
            const VkImageMemoryBarrier2 imageBarrier{
                .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                .srcStageMask = srcStage,
                .srcAccessMask = srcAccess,
                .dstStageMask = dstStage,
                .dstAccessMask = dstAccess,
                .oldLayout = from,
                .newLayout = to,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = image.Image,
                .subresourceRange = color,
            };
            const VkDependencyInfo dependency{ .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = 1, .pImageMemoryBarriers = &imageBarrier };
            vk.vkCmdPipelineBarrier2(commands, &dependency);
        };
        // The acquire semaphore is waited on at the transfer stage, which this barrier
        // starts from.
        barrier(VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        const VkClearColorValue black{};
        vk.vkCmdClearColorImage(commands, image.Image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &color);
        if (source)
        {
            transition(*source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            barrier(VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
            // Fit the image inside the window at the aspect it is shown at, centered.
            const Extent size = source->Description.Size;
            const double shown = aspect > 0.f ? double(aspect) : double(size.Width) / size.Height;
            const double fitted = std::min(double(m_SwapchainExtent.width), m_SwapchainExtent.height * shown);
            const auto width = static_cast<std::int32_t>(fitted);
            const auto height = static_cast<std::int32_t>(fitted / shown);
            const auto left = static_cast<std::int32_t>((m_SwapchainExtent.width - width) / 2);
            const auto top = static_cast<std::int32_t>((m_SwapchainExtent.height - height) / 2);
            const VkImageBlit region{
                .srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
                .srcOffsets = { { 0, 0, 0 }, { static_cast<std::int32_t>(size.Width), static_cast<std::int32_t>(size.Height), 1 } },
                .dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
                .dstOffsets = { { left, top, 0 }, { left + width, top + height, 1 } },
            };
            vk.vkCmdBlitImage(commands, source->Image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image.Image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region, VK_FILTER_LINEAR);
        }
        barrier(VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE);
    }

    void VulkanRenderer::present(const PresentInfo& present)
    {
        if (m_Lost || !m_Frame)
        {
            return;
        }
        const VulkanLoader& vk = *m_Vulkan;
        Target* source = nullptr;
        if (const auto it = m_Targets.find(present.Source.Value); it != m_Targets.end())
        {
            source = &it->second;
        }

        if (present.VerticalSync != m_Paced)
        {
            // A new swapchain, in the other present mode.
            m_Paced = present.VerticalSync;
            m_SwapchainStale = true;
        }
        if (present.HDR10 != m_HDR10 && (!present.HDR10 || m_HDRFormat != VK_FORMAT_UNDEFINED))
        {
            // A new swapchain, in the other colour space.
            m_HDR10 = present.HDR10;
            m_SwapchainStale = true;
            logLine("vulkan: output {}", m_HDR10 ? "HDR10" : "SDR");
        }

        // Acquire an image to present into, where there is a window to show it in and the
        // frame is to be shown.
        std::optional<std::uint32_t> imageIndex;
        if (present.Shown && !m_Surface)
        {
            restoreSurface();
        }
        if (present.Shown && m_Surface && updateSwapchain())
        {
            std::uint32_t index = 0;
            const VkResult acquired = vk.vkAcquireNextImageKHR(m_Device, m_Swapchain, std::numeric_limits<std::uint64_t>::max(), m_Frame->Acquired, VK_NULL_HANDLE, &index);
            if (acquired == VK_SUCCESS || acquired == VK_SUBOPTIMAL_KHR)
            {
                imageIndex = index;
                m_SwapchainStale = acquired == VK_SUBOPTIMAL_KHR;
            }
            else if (acquired == VK_ERROR_OUT_OF_DATE_KHR)
            {
                m_SwapchainStale = true;
            }
            else if (acquired == VK_ERROR_SURFACE_LOST_KHR)
            {
                loseSurface();
            }
            else
            {
                fail("vkAcquireNextImageKHR", acquired);
                return;
            }
        }
        if (imageIndex)
        {
            recordPresentation(source, present.Aspect, m_SwapchainImages[*imageIndex]);
        }
        else if (source)
        {
            // Nothing to show it on: leave it ready to be copied from.
            transition(*source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        }
        if (const VkResult result = vk.vkEndCommandBuffer(m_Frame->Commands); result != VK_SUCCESS)
        {
            fail("vkEndCommandBuffer", result);
            return;
        }
        std::array<VkCommandBufferSubmitInfo, 2> commands{};
        std::uint32_t commandCount = 0;
        if (m_Frame->UploadsBegun)
        {
            if (const VkResult result = vk.vkEndCommandBuffer(m_Frame->Uploads); result != VK_SUCCESS)
            {
                fail("vkEndCommandBuffer", result);
                return;
            }
            commands[commandCount++] = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, .commandBuffer = m_Frame->Uploads };
        }
        commands[commandCount++] = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, .commandBuffer = m_Frame->Commands };
        const VkSemaphoreSubmitInfo wait{
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
            .semaphore = m_Frame->Acquired,
            .stageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT,
        };
        std::array<VkSemaphoreSubmitInfo, 2> signals{ {
            {
                .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
                .semaphore = m_Timeline,
                .value = m_Submitted + 1,
                .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
            },
        } };
        if (imageIndex)
        {
            signals[1] = {
                .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
                .semaphore = m_SwapchainImages[*imageIndex].Rendered,
                .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
            };
        }
        const VkSubmitInfo2 submit{
            .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
            .waitSemaphoreInfoCount = imageIndex ? 1u : 0u,
            .pWaitSemaphoreInfos = imageIndex ? &wait : nullptr,
            .commandBufferInfoCount = commandCount,
            .pCommandBufferInfos = commands.data(),
            .signalSemaphoreInfoCount = imageIndex ? 2u : 1u,
            .pSignalSemaphoreInfos = signals.data(),
        };
        if (const VkResult result = vk.vkQueueSubmit2(m_Queue, 1, &submit, VK_NULL_HANDLE); result != VK_SUCCESS)
        {
            fail("vkQueueSubmit2", result);
            return;
        }
        m_Frame->Completion = ++m_Submitted;
        m_Frame = nullptr;

        if (imageIndex)
        {
            const VkPresentInfoKHR info{
                .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
                .waitSemaphoreCount = 1,
                .pWaitSemaphores = &m_SwapchainImages[*imageIndex].Rendered,
                .swapchainCount = 1,
                .pSwapchains = &m_Swapchain,
                .pImageIndices = &*imageIndex,
            };
            const VkResult presented = vk.vkQueuePresentKHR(m_Queue, &info);
            if (presented == VK_SUBOPTIMAL_KHR || presented == VK_ERROR_OUT_OF_DATE_KHR)
            {
                m_SwapchainStale = true;
            }
            else if (presented == VK_ERROR_SURFACE_LOST_KHR)
            {
                loseSurface();
            }
            else if (presented != VK_SUCCESS)
            {
                fail("vkQueuePresentKHR", presented);
            }
        }
    }
}
