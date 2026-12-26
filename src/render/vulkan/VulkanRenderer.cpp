#include "render/vulkan/VulkanRenderer.hpp"

#include <runner/Log.hpp>
#include <runner/render/vulkan/Picture.hpp>
#ifdef __ANDROID__
#include "platform/android/Waydroid.hpp"
#endif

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
        constexpr std::uint32_t RequiredVersion = VK_API_VERSION_1_1; ///< Minimum supported loader and device version.
        /// Extensions bringing newer core functionality to Vulkan 1.1 devices.
        ///
        /// The renderer needs dynamic rendering and its dependencies, synchronization2, timeline semaphores and
        /// both extended dynamic state feature sets.
        constexpr std::array RequiredExtensions{
            VK_KHR_CREATE_RENDERPASS_2_EXTENSION_NAME,
            VK_KHR_DEPTH_STENCIL_RESOLVE_EXTENSION_NAME,
            VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME,
            VK_KHR_SYNCHRONIZATION_2_EXTENSION_NAME,
            VK_KHR_TIMELINE_SEMAPHORE_EXTENSION_NAME,
            VK_EXT_EXTENDED_DYNAMIC_STATE_EXTENSION_NAME,
            VK_EXT_EXTENDED_DYNAMIC_STATE_2_EXTENSION_NAME,
        };

        /// Dependencies of inline ray queries with the renderer's Vulkan 1.1 instance.
        constexpr std::array QueryExtensions{
            VK_KHR_RAY_QUERY_EXTENSION_NAME,
            VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME,
            VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME,
            VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME,
            VK_EXT_DESCRIPTOR_INDEXING_EXTENSION_NAME,
            VK_KHR_SPIRV_1_4_EXTENSION_NAME,
            VK_KHR_SHADER_FLOAT_CONTROLS_EXTENSION_NAME,
        };

        /// Self-referencing feature chain for querying support and enabling required features on a device.
        struct RequiredFeatures
        {
            /// Head of the chain enabling draws without render pass objects.
            VkPhysicalDeviceDynamicRenderingFeaturesKHR DynamicRendering{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR };
            /// Support for the barrier and submission operations used by the renderer.
            VkPhysicalDeviceSynchronization2FeaturesKHR Synchronization2{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES_KHR };
            /// Support for tracking completed submissions with one increasing counter.
            VkPhysicalDeviceTimelineSemaphoreFeaturesKHR TimelineSemaphore{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES_KHR };
            /// Dynamic culling, winding, depth and stencil controls.
            VkPhysicalDeviceExtendedDynamicStateFeaturesEXT DynamicState{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_FEATURES_EXT };
            /// Dynamic depth bias enable and the link to optional device features.
            VkPhysicalDeviceExtendedDynamicState2FeaturesEXT DynamicState2{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_2_FEATURES_EXT };

            /// Keeps feature links pointing to the fields of the original chain.
            RequiredFeatures(const RequiredFeatures&) = delete;
            /// Prevents overwriting the chain with pointers into another object.
            RequiredFeatures& operator=(const RequiredFeatures&) = delete;

            /// Builds the mandatory feature chain for a query or a device creation request.
            ///
            /// @param enabled True to enable every required feature, false to clear the fields for a query.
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

            /// Appends optional feature structures to the mandatory chain.
            ///
            /// @param next Additional feature chain, or null to terminate here.
            /// @return Address of the first structure to assign to pNext.
            /// @note This object and the appended structures must outlive the Vulkan call using the result.
            void* Chain(void* next) noexcept
            {
                DynamicState2.pNext = next;
                return &DynamicRendering;
            }

            /// Checks the mandatory feature bits returned by a device query.
            ///
            /// @return True only when the device supplies every required feature.
            bool HasAll() const noexcept
            {
                return DynamicRendering.dynamicRendering && Synchronization2.synchronization2 && TimelineSemaphore.timelineSemaphore && DynamicState.extendedDynamicState && DynamicState2.extendedDynamicState2;
            }
        };

        /// Development layer that reports Vulkan usage errors.
        constexpr const char* ValidationLayer = "VK_LAYER_KHRONOS_validation";

        /// Checks whether this run requested development validation.
        ///
        /// @return True when RUNNER_VULKAN_VALIDATION equals 1.
        bool IsValidationRequested()
        {
            const char* value = std::getenv("RUNNER_VULKAN_VALIDATION");
            return value && std::string_view(value) == "1";
        }

        /// Forwards a validation warning or error to the host log.
        ///
        /// @param data Message borrowed from the debug messenger.
        /// @return VK_FALSE so validation does not abort the operation.
        VKAPI_ATTR VkBool32 VKAPI_CALL DebugMessage(VkDebugUtilsMessageSeverityFlagBitsEXT, VkDebugUtilsMessageTypeFlagsEXT, const VkDebugUtilsMessengerCallbackDataEXT* data, void*)
        {
            LogLine("vulkan: {}", data->pMessage);
            return VK_FALSE;
        }

        /// Selects the image aspects covered by an attachment barrier or copy.
        ///
        /// @param format Target pixel format.
        /// @return Both depth and stencil for a combined target, depth alone for Depth16, otherwise colour.
        VkImageAspectFlags Aspects(Format format)
        {
            if (format == Format::Depth24Stencil8)
            {
                return VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
            }
            return format == Format::Depth16 ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
        }

        /// Orders devices of equal presentation capability by device type.
        ///
        /// @param type Physical device class reported by the driver.
        /// @return Descending scores for discrete, integrated, virtual and CPU devices, with zero for other
        ///         types.
        int DeviceRank(VkPhysicalDeviceType type)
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

        /// Synchronization scope associated with the way an image layout is used.
        struct LayoutUse
        {
            VkPipelineStageFlags2 Stages; ///< Pipeline stages participating in the access.
            VkAccessFlags2 Access;        ///< Memory operations that a barrier must make visible or wait for.
        };

        /// Determines the stage and access masks for one side of an image barrier.
        ///
        /// @param layout Image layout before or after the barrier.
        /// @param compute Whether the queue can read the image in a compute dispatch.
        /// @return Attachment, sampling or transfer scope, or empty masks for other layouts.
        LayoutUse GetLayoutUse(VkImageLayout layout, bool compute)
        {
            switch (layout)
            {
            case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
                return { VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT };
            case VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:
                // Depth and stencil resolves write during colour attachment output.
                return { VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT };
            case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:
                return { VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | (compute ? VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT : 0), VK_ACCESS_2_SHADER_SAMPLED_READ_BIT };
            case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:
                return { VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT };
            case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:
                return { VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT };
            default:
                return { VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE };
            }
        }
    }

    VkFormat VulkanRenderer::VulkanFormat(Format format) const
    {
        switch (format)
        {
        case Format::BGRA8:
            return VK_FORMAT_B8G8R8A8_UNORM;
        case Format::Depth24Stencil8:
            return depthStencilFormat;
        case Format::Depth16:
            return VK_FORMAT_D16_UNORM;
        case Format::BC1:
            return VK_FORMAT_BC1_RGBA_UNORM_BLOCK;
        case Format::BC2:
            return VK_FORMAT_BC2_UNORM_BLOCK;
        case Format::BC3:
            return VK_FORMAT_BC3_UNORM_BLOCK;
        case Format::BC7:
            return VK_FORMAT_BC7_UNORM_BLOCK;
        case Format::RGB10A2:
            return VK_FORMAT_A2B10G10R10_UNORM_PACK32;
        case Format::RGBA16:
            return VK_FORMAT_R16G16B16A16_UNORM;
        case Format::Unknown:
            break;
        }
        return VK_FORMAT_UNDEFINED;
    }

    std::unique_ptr<VulkanRenderer> VulkanRenderer::Create(platform::Window* window, bool paced, std::string& failure)
    {
        auto vulkan = VulkanLoader::Load();
        if (!vulkan)
        {
            failure = "no Vulkan loader";
            return nullptr;
        }
        std::unique_ptr<VulkanRenderer> renderer(new VulkanRenderer(std::move(vulkan), window, paced));
        if (!renderer->Initialize(failure))
        {
            return nullptr;
        }
        return renderer;
    }

    VulkanRenderer::VulkanRenderer(std::unique_ptr<VulkanLoader> loader, platform::Window* hostWindow, bool pacing) :
        vulkan(std::move(loader)),
        window(hostWindow),
        paced(pacing)
    {
        capabilities.Backend = BackendKind::Vulkan;
    }

    VulkanRenderer::~VulkanRenderer()
    {
        const VulkanLoader& vk = *vulkan;
        if (device)
        {
            WaitForPresentation();
            // Its workers stop, and its pipelines go, before the shaders they use.
            pipelines.reset();
            DestroySwapchain();
            for (auto& [handle, target] : targets)
            {
                DestroyTargetResources(target);
            }
            for (auto& [handle, texture] : textures)
            {
                DestroyTextureResources(texture);
            }
            for (auto& [handle, buffer] : buffers)
            {
                DestroyBufferResources(buffer);
            }
            for (Deferred& pending : deferred)
            {
                pending.Destroy();
            }
            for (auto& [handle, module] : shaders)
            {
                vk.vkDestroyShaderModule(device, module, nullptr);
            }
            for (auto& [description, sampler] : samplers)
            {
                vk.vkDestroySampler(device, sampler, nullptr);
            }
            if (pipelineLayout)
            {
                vk.vkDestroyPipelineLayout(device, pipelineLayout, nullptr);
            }
            for (const VkDescriptorSetLayout layout : { setLayout, uniformSetLayout })
            {
                if (layout)
                {
                    vk.vkDestroyDescriptorSetLayout(device, layout, nullptr);
                }
            }
            for (FrameSlot& slot : slots)
            {
                for (const StreamBlock& block : slot.Stream)
                {
                    vk.vkDestroyBuffer(device, block.Buffer, nullptr);
                    vk.vkFreeMemory(device, block.Memory, nullptr);
                }
                for (const VkDescriptorPool pool : slot.DescriptorPools)
                {
                    vk.vkDestroyDescriptorPool(device, pool, nullptr);
                }
                if (slot.ComputePool)
                    vk.vkDestroyCommandPool(device, slot.ComputePool, nullptr);
                if (slot.Computed)
                    vk.vkDestroySemaphore(device, slot.Computed, nullptr);
                if (slot.Pool)
                {
                    vk.vkDestroyCommandPool(device, slot.Pool, nullptr);
                }
                if (slot.Acquired)
                {
                    vk.vkDestroySemaphore(device, slot.Acquired, nullptr);
                }
            }
            if (timeline)
            {
                vk.vkDestroySemaphore(device, timeline, nullptr);
            }
            if (timestamps)
                vk.vkDestroyQueryPool(device, timestamps, nullptr);
            vk.vkDestroyDevice(device, nullptr);
        }
        if (surface)
        {
            vk.vkDestroySurfaceKHR(instance, surface, nullptr);
        }
        if (messenger)
        {
            vk.vkDestroyDebugUtilsMessengerEXT(instance, messenger, nullptr);
        }
        if (instance)
        {
            vk.vkDestroyInstance(instance, nullptr);
        }
    }

    bool VulkanRenderer::Initialize(std::string& failure)
    {
        return CreateInstance(failure) && SelectDevice(failure) && CreateDevice(failure) && CreateFrameSlots(failure) && CreateDrawResources(failure);
    }

    bool VulkanRenderer::CreateInstance(std::string& failure)
    {
        VulkanLoader& vk = *vulkan;
        std::uint32_t version = 0;
        vk.vkEnumerateInstanceVersion(&version);
        if (version < RequiredVersion)
        {
            failure = std::format("the Vulkan loader is version {}.{}, 1.1 is needed", VK_API_VERSION_MAJOR(version), VK_API_VERSION_MINOR(version));
            return false;
        }

        std::vector<const char*> layers;
        std::vector<const char*> extensions;
        if (window)
        {
            extensions = window->GetVulkanInstanceExtensions();
            if (extensions.empty())
            {
                LogLine("vulkan: no surface extensions, rendering offscreen");
                window = nullptr;
            }
            else
            {
                // Colour spaces beyond sRGB, for HDR10 output, where the loader has them.
                std::uint32_t count = 0;
                vk.vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr);
                std::vector<VkExtensionProperties> available(count);
                vk.vkEnumerateInstanceExtensionProperties(nullptr, &count, available.data());
                colourSpaces = std::ranges::any_of(available, [](const VkExtensionProperties& extension)
                {
                    return std::strcmp(extension.extensionName, VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME) == 0;
                });
                if (colourSpaces)
                {
                    extensions.push_back(VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME);
                }
            }
        }
        if (IsValidationRequested())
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
                LogLine("vulkan: validation requested, {} not installed", ValidationLayer);
            }
        }

        apiVersion = std::min(version, VK_API_VERSION_1_2);
        const VkApplicationInfo application{
            .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
            .pApplicationName = "bRunner",
            .applicationVersion = VK_MAKE_API_VERSION(0, 0, 1, 0),
            .pEngineName = "bRunner",
            .engineVersion = VK_MAKE_API_VERSION(0, 0, 1, 0),
            .apiVersion = apiVersion,
        };
        const VkInstanceCreateInfo info{
            .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
            .pApplicationInfo = &application,
            .enabledLayerCount = static_cast<std::uint32_t>(layers.size()),
            .ppEnabledLayerNames = layers.data(),
            .enabledExtensionCount = static_cast<std::uint32_t>(extensions.size()),
            .ppEnabledExtensionNames = extensions.data(),
        };
        if (const VkResult result = vk.vkCreateInstance(&info, nullptr, &instance); result != VK_SUCCESS)
        {
            failure = std::format("vkCreateInstance failed with {}", static_cast<int>(result));
            return false;
        }
        if (!vk.LoadInstanceFunctions(instance))
        {
            failure = "the Vulkan loader lacks instance functions";
            return false;
        }
        if (window)
        {
            if (vk.LoadSurfaceFunctions(instance))
            {
                surfaceGeneration = window->GetSurfaceGeneration();
                surface = window->CreateVulkanSurface(instance);
            }
            if (!surface)
            {
                LogLine("vulkan: surface creation failed, rendering offscreen");
            }
        }
        if (!layers.empty())
        {
            vk.LoadDebugFunctions(instance);
            const VkDebugUtilsMessengerCreateInfoEXT messengerInfo{
                .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
                .messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,
                .messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT,
                .pfnUserCallback = DebugMessage,
            };
            if (vk.vkCreateDebugUtilsMessengerEXT)
            {
                vk.vkCreateDebugUtilsMessengerEXT(instance, &messengerInfo, nullptr, &messenger);
            }
        }
        return true;
    }

    bool VulkanRenderer::SelectDevice(std::string& failure)
    {
        const VulkanLoader& vk = *vulkan;
        std::uint32_t count = 0;
        vk.vkEnumeratePhysicalDevices(instance, &count, nullptr);
        std::vector<VkPhysicalDevice> devices(count);
        vk.vkEnumeratePhysicalDevices(instance, &count, devices.data());

        int bestRank = -1;
        bool bestPresents = false;
        for (VkPhysicalDevice candidate : devices)
        {
            VkPhysicalDeviceProperties properties;
            vk.vkGetPhysicalDeviceProperties(candidate, &properties);
            if (properties.apiVersion < RequiredVersion || !DeviceHasRequirements(candidate))
            {
                continue;
            }
            std::uint32_t familyCount = 0;
            vk.vkGetPhysicalDeviceQueueFamilyProperties(candidate, &familyCount, nullptr);
            std::vector<VkQueueFamilyProperties> families(familyCount);
            vk.vkGetPhysicalDeviceQueueFamilyProperties(candidate, &familyCount, families.data());
            // A graphics queue that can present to the window, or else any graphics queue.
            std::optional<std::uint32_t> family;
            bool presents = false;
            for (std::uint32_t i = 0; i < familyCount && !presents; i++)
            {
                if ((families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) == 0)
                {
                    continue;
                }
                presents = DeviceCanPresent(candidate, i);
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
            const int rank = DeviceRank(properties.deviceType) + (presents ? 8 : 0);
            if (rank > bestRank)
            {
                bestRank = rank;
                bestPresents = presents;
                physicalDevice = candidate;
                queueFamily = *family;
                capabilities.Compute = (families[*family].queueFlags & VK_QUEUE_COMPUTE_BIT) != 0;
                capabilities.DeviceName = properties.deviceName;
                capabilities.MaxTargetSize = properties.limits.maxImageDimension2D;
            }
        }
        if (!physicalDevice)
        {
            failure = "no Vulkan 1.1 device with the required extensions and a graphics queue";
            return false;
        }
        vk.vkGetPhysicalDeviceMemoryProperties(physicalDevice, &memoryProperties);
        VkPhysicalDeviceProperties properties;
        vk.vkGetPhysicalDeviceProperties(physicalDevice, &properties);
        apiVersion = std::min(apiVersion, properties.apiVersion);
        capabilities.MaxAnisotropy = properties.limits.maxSamplerAnisotropy;
        uniformAlignment = std::max<VkDeviceSize>(properties.limits.minUniformBufferOffsetAlignment, 16);

        // Depth with stencil: 24-bit depth as the console's, or else 32-bit, which every
        // device has one of.
        for (const VkFormat format : { VK_FORMAT_D24_UNORM_S8_UINT, VK_FORMAT_D32_SFLOAT_S8_UINT })
        {
            VkFormatProperties support;
            vk.vkGetPhysicalDeviceFormatProperties(physicalDevice, format, &support);
            const VkFormatFeatureFlags needed = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
            if ((support.optimalTilingFeatures & needed) == needed)
            {
                depthStencilFormat = format;
                break;
            }
        }
        if (depthStencilFormat == VK_FORMAT_UNDEFINED)
        {
            failure = "the device has no sampled depth and stencil format";
            return false;
        }
        VkPhysicalDeviceDepthStencilResolveProperties resolve{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEPTH_STENCIL_RESOLVE_PROPERTIES };
        VkPhysicalDeviceProperties2 info{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &resolve };
        vk.vkGetPhysicalDeviceProperties2(physicalDevice, &info);
        if ((resolve.supportedDepthResolveModes & resolve.supportedStencilResolveModes & VK_RESOLVE_MODE_SAMPLE_ZERO_BIT) != 0)
        {
            auto counts = properties.limits.framebufferColorSampleCounts & properties.limits.framebufferDepthSampleCounts & properties.limits.framebufferStencilSampleCounts;
            sampledDepthCounts = counts;
            for (auto format : { Format::BGRA8, Format::Depth24Stencil8, Format::Depth16 })
            {
                VkImageFormatProperties image{};
                const VkImageUsageFlags usage = IsDepth(format) ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
                if (vk.vkGetPhysicalDeviceImageFormatProperties(physicalDevice, VulkanFormat(format), VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, usage, 0, &image) != VK_SUCCESS)
                    counts = 1;
                counts &= image.sampleCounts;
                if (IsDepth(format))
                {
                    if (vk.vkGetPhysicalDeviceImageFormatProperties(physicalDevice, VulkanFormat(format), VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, usage | VK_IMAGE_USAGE_SAMPLED_BIT, 0, &image) != VK_SUCCESS)
                        sampledDepthCounts = 0;
                    else
                        sampledDepthCounts &= image.sampleCounts;
                }
            }
            capabilities.SampleCounts |= counts & (VK_SAMPLE_COUNT_2_BIT | VK_SAMPLE_COUNT_4_BIT | VK_SAMPLE_COUNT_8_BIT);
        }
        LogLine("vulkan: supported raster sample mask {:#x}", capabilities.SampleCounts);
        // Title colour surfaces take sixteen bits per channel where the device renders, blends,
        // filters, copies and multisamples them as it does BGRA8. RUNNER_TITLE_COLOUR=8 keeps
        // eight.
        if (const char* depth = std::getenv("RUNNER_TITLE_COLOUR"); !(depth && std::string_view(depth) == "8"))
        {
            VkFormatProperties support;
            vk.vkGetPhysicalDeviceFormatProperties(physicalDevice, VulkanFormat(Format::RGBA16), &support);
            constexpr VkFormatFeatureFlags Needed = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT | VK_FORMAT_FEATURE_TRANSFER_SRC_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT | VK_FORMAT_FEATURE_BLIT_SRC_BIT;
            constexpr VkImageUsageFlags Usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
            VkImageFormatProperties deep{};
            VkImageFormatProperties shallow{};
            if ((support.optimalTilingFeatures & Needed) == Needed && vk.vkGetPhysicalDeviceImageFormatProperties(physicalDevice, VulkanFormat(Format::RGBA16), VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, Usage, 0, &deep) == VK_SUCCESS && vk.vkGetPhysicalDeviceImageFormatProperties(physicalDevice, VulkanFormat(Format::BGRA8), VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, Usage, 0, &shallow) == VK_SUCCESS && (deep.sampleCounts & shallow.sampleCounts) == shallow.sampleCounts && deep.maxExtent.width >= shallow.maxExtent.width && deep.maxExtent.height >= shallow.maxExtent.height)
            {
                capabilities.TitleColor = Format::RGBA16;
            }
        }
        LogLine("vulkan: maximum title colour {}", capabilities.TitleColor == Format::RGBA16 ? "rgba16" : "bgra8");
        if (surface && !bestPresents)
        {
            LogLine("vulkan: {} cannot present, rendering offscreen", capabilities.DeviceName);
            vk.vkDestroySurfaceKHR(instance, surface, nullptr);
            surface = VK_NULL_HANDLE;
        }
        return true;
    }

    bool VulkanRenderer::DeviceHasRequirements(VkPhysicalDevice candidate) const
    {
        const VulkanLoader& vk = *vulkan;
        std::uint32_t count = 0;
        vk.vkEnumerateDeviceExtensionProperties(candidate, nullptr, &count, nullptr);
        std::vector<VkExtensionProperties> extensions(count);
        vk.vkEnumerateDeviceExtensionProperties(candidate, nullptr, &count, extensions.data());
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
        VkPhysicalDeviceFeatures2 query{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = features.Chain(nullptr) };
        vk.vkGetPhysicalDeviceFeatures2(candidate, &query);
        return features.HasAll();
    }

    bool VulkanRenderer::DeviceLinksQuickly(VkPhysicalDevice candidate) const
    {
        const VulkanLoader& vk = *vulkan;
        std::uint32_t count = 0;
        vk.vkEnumerateDeviceExtensionProperties(candidate, nullptr, &count, nullptr);
        std::vector<VkExtensionProperties> extensions(count);
        vk.vkEnumerateDeviceExtensionProperties(candidate, nullptr, &count, extensions.data());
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
        vk.vkGetPhysicalDeviceFeatures2(candidate, &features);
        VkPhysicalDeviceGraphicsPipelineLibraryPropertiesEXT property{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_GRAPHICS_PIPELINE_LIBRARY_PROPERTIES_EXT };
        VkPhysicalDeviceProperties2 properties{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &property };
        vk.vkGetPhysicalDeviceProperties2(candidate, &properties);
        return feature.graphicsPipelineLibrary && property.graphicsPipelineLibraryFastLinking;
    }

    bool VulkanRenderer::DevicePushesDescriptors(VkPhysicalDevice candidate) const
    {
        const VulkanLoader& vk = *vulkan;
        std::uint32_t count = 0;
        vk.vkEnumerateDeviceExtensionProperties(candidate, nullptr, &count, nullptr);
        std::vector<VkExtensionProperties> extensions(count);
        vk.vkEnumerateDeviceExtensionProperties(candidate, nullptr, &count, extensions.data());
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
        vk.vkGetPhysicalDeviceProperties2(candidate, &properties);
        return property.maxPushDescriptors >= binding::FirstTexture + binding::TextureSlots;
    }

    bool VulkanRenderer::DeviceCanPresent(VkPhysicalDevice candidate, std::uint32_t family) const
    {
        const VulkanLoader& vk = *vulkan;
        if (!surface)
        {
            return false;
        }
        VkBool32 supported = VK_FALSE;
        if (vk.vkGetPhysicalDeviceSurfaceSupportKHR(candidate, family, surface, &supported) != VK_SUCCESS || !supported)
        {
            return false;
        }
        std::uint32_t count = 0;
        vk.vkEnumerateDeviceExtensionProperties(candidate, nullptr, &count, nullptr);
        std::vector<VkExtensionProperties> extensions(count);
        vk.vkEnumerateDeviceExtensionProperties(candidate, nullptr, &count, extensions.data());
        return std::ranges::any_of(extensions, [](const VkExtensionProperties& extension)
        {
            return std::strcmp(extension.extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME) == 0;
        });
    }

    bool VulkanRenderer::CreateDevice(std::string& failure)
    {
        VulkanLoader& vk = *vulkan;
        // The required extensions' features, which SelectDevice checked the device has.
        RequiredFeatures required(true);
        // Block-compressed textures and depth clamping are used where the device has them.
        VkPhysicalDeviceFeatures2 available{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2 };
        vk.vkGetPhysicalDeviceFeatures2(physicalDevice, &available);
        if (!available.features.samplerAnisotropy)
            capabilities.MaxAnisotropy = 1.0f;
        capabilities.BlockCompression = available.features.textureCompressionBC == VK_TRUE;
        capabilities.DepthClamp = available.features.depthClamp == VK_TRUE;
        capabilities.Buffers = true;
        // Fallback shaders stand in for pipelines still being built where the device links
        // pipelines from libraries quickly; elsewhere draws wait for their pipelines.
        // RUNNER_FALLBACK_SHADERS=0 turns them off.
        const char* fallbackSetting = std::getenv("RUNNER_FALLBACK_SHADERS");
        capabilities.FallbackShaders = !(fallbackSetting && std::string_view(fallbackSetting) == "0") && DeviceLinksQuickly(physicalDevice);
        fallbackAlways = capabilities.FallbackShaders && fallbackSetting && std::string_view(fallbackSetting) == "always";
        // Draws push their descriptors where the device pushes as many as a draw has.
        const char* pushSetting = std::getenv("RUNNER_PUSH_DESCRIPTORS");
        const std::string_view preference = pushSetting ? pushSetting : "";
        // On Adreno 830, switching from ray tracing back to title draws
        // can put the HUD atlas over the scene and wash out the weapon.
        // Pooled sets with a separate write per binding fixed both on device.
        separateTextureWrites = preference == "separate" || (capabilities.DeviceName == "Adreno (TM) 830" && preference != "1");
        pushDescriptors = !separateTextureWrites && preference != "0" && DevicePushesDescriptors(physicalDevice);
        if (separateTextureWrites)
            LogLine("vulkan: pooled texture descriptors with individual bindings on {}", capabilities.DeviceName);
        VkPhysicalDeviceGraphicsPipelineLibraryFeaturesEXT libraries{
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_GRAPHICS_PIPELINE_LIBRARY_FEATURES_EXT,
            .graphicsPipelineLibrary = VK_TRUE,
        };
        capabilities.SampleShading = available.features.sampleRateShading;
        VkPhysicalDeviceBufferDeviceAddressFeatures addresses{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES };
        VkPhysicalDeviceAccelerationStructureFeaturesKHR structures{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR, .pNext = &addresses };
        VkPhysicalDeviceRayQueryFeaturesKHR queries{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR, .pNext = &structures };
        void* optional = capabilities.FallbackShaders ? &libraries : nullptr;
        std::uint32_t extensionCount = 0;
        vk.vkEnumerateDeviceExtensionProperties(physicalDevice, nullptr, &extensionCount, nullptr);
        std::vector<VkExtensionProperties> offered(extensionCount);
        vk.vkEnumerateDeviceExtensionProperties(physicalDevice, nullptr, &extensionCount, offered.data());
        bool canBuild = capabilities.Compute && available.features.shaderStorageImageExtendedFormats;
#if defined(__ANDROID__) && defined(__aarch64__)
        // libndk_translation 0.2.3 advertises ray queries but records a write to
        // GPU address zero even for a one-triangle vkCmdBuildAccelerationStructuresKHR.
        if (canBuild && platform::waydroid::HasBrokenAccelerationStructureBuilds())
        {
            LogLine("vulkan: ray queries disabled, Waydroid libndk_translation loses build addresses");
            canBuild = false;
        }
#endif
        if (canBuild)
        {
            if (std::ranges::all_of(QueryExtensions, [&](std::string_view name)
            {
                return std::ranges::any_of(offered, [name](const auto& item)
                {
                    return name == item.extensionName;
                });
            }))
            {
                VkPhysicalDeviceFeatures2 supported{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &queries };
                vk.vkGetPhysicalDeviceFeatures2(physicalDevice, &supported);
                if (queries.rayQuery && structures.accelerationStructure && addresses.bufferDeviceAddress)
                {
                    capabilities.RayQueries = true;
                    addresses = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES, .pNext = optional, .bufferDeviceAddress = VK_TRUE };
                    structures = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR, .pNext = &addresses, .accelerationStructure = VK_TRUE };
                    optional = &queries;
                }
            }
        }
        // Compute observers can supply SPIR-V 1.5 programs with narrow arithmetic.
        VkPhysicalDeviceShaderFloat16Int8Features narrow{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES };
        VkPhysicalDevice16BitStorageFeatures storage{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES, .pNext = &narrow };
        VkPhysicalDevice8BitStorageFeatures bytes{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_8BIT_STORAGE_FEATURES, .pNext = &storage };
        VkPhysicalDeviceSubgroupSizeControlFeaturesEXT groups{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_FEATURES_EXT, .pNext = &bytes };
        VkPhysicalDeviceComputeShaderDerivativesFeaturesKHR derivatives{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COMPUTE_SHADER_DERIVATIVES_FEATURES_KHR };
        bool groupControl = false;
        bool formatFeatures = false;
        if (capabilities.Compute && apiVersion >= VK_API_VERSION_1_2)
        {
            const auto offers = [&](std::string_view name)
            {
                return std::ranges::any_of(offered, [name](const auto& item)
                {
                    return name == item.extensionName;
                });
            };
            groupControl = offers(VK_EXT_SUBGROUP_SIZE_CONTROL_EXTENSION_NAME);
            formatFeatures = offers(VK_KHR_FORMAT_FEATURE_FLAGS_2_EXTENSION_NAME);
            if (offers(VK_KHR_COMPUTE_SHADER_DERIVATIVES_EXTENSION_NAME))
                narrow.pNext = &derivatives;
            VkPhysicalDeviceFeatures2 supported{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = groupControl ? static_cast<void*>(&groups) : &bytes };
            vk.vkGetPhysicalDeviceFeatures2(physicalDevice, &supported);
            if (derivatives.computeDerivativeGroupLinear)
                derivatives.pNext = optional;
            else
                narrow.pNext = optional;
            optional = supported.pNext;
        }
        const VkPhysicalDeviceFeatures2 features{
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
            .pNext = required.Chain(optional),
            .features = {
                .sampleRateShading = available.features.sampleRateShading,
                .depthClamp = available.features.depthClamp,
                .wideLines = available.features.wideLines,
                .samplerAnisotropy = available.features.samplerAnisotropy,
                .textureCompressionBC = available.features.textureCompressionBC,
                .shaderStorageImageExtendedFormats = available.features.shaderStorageImageExtendedFormats,
                .shaderStorageImageReadWithoutFormat = available.features.shaderStorageImageReadWithoutFormat,
                .shaderStorageImageWriteWithoutFormat = available.features.shaderStorageImageWriteWithoutFormat,
                .shaderInt16 = available.features.shaderInt16,
            },
        };
        auto plan = PlanQueues();
        std::vector<const char*> extensions(RequiredExtensions.begin(), RequiredExtensions.end());
        if (formatFeatures)
            extensions.push_back(VK_KHR_FORMAT_FEATURE_FLAGS_2_EXTENSION_NAME);
        linearDerivatives = derivatives.computeDerivativeGroupLinear;
        if (linearDerivatives)
            extensions.push_back(VK_KHR_COMPUTE_SHADER_DERIVATIVES_EXTENSION_NAME);
        if (groupControl)
            extensions.push_back(VK_EXT_SUBGROUP_SIZE_CONTROL_EXTENSION_NAME);
        if (capabilities.RayQueries)
            extensions.insert(extensions.end(), QueryExtensions.begin(), QueryExtensions.end());
        if (surface)
        {
            extensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
        }
        if (capabilities.FallbackShaders)
        {
            extensions.push_back(VK_KHR_PIPELINE_LIBRARY_EXTENSION_NAME);
            extensions.push_back(VK_EXT_GRAPHICS_PIPELINE_LIBRARY_EXTENSION_NAME);
        }
        if (pushDescriptors)
        {
            extensions.push_back(VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME);
        }
        VkDeviceCreateInfo info{
            .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
            .pNext = &features,
            .queueCreateInfoCount = static_cast<std::uint32_t>(plan.size()),
            .pQueueCreateInfos = plan.data(),
            .enabledExtensionCount = static_cast<std::uint32_t>(extensions.size()),
            .ppEnabledExtensionNames = extensions.data(),
        };
        bool independent = plan.size() > 1 || plan.front().queueCount > 1;
        auto result = vk.vkCreateDevice(physicalDevice, &info, nullptr, &device);
        if (result != VK_SUCCESS && independent && separatePresentation && computeQueue.Family != VK_QUEUE_FAMILY_IGNORED)
        {
            auto it = std::ranges::find(plan, computeQueue.Family, &VkDeviceQueueCreateInfo::queueFamilyIndex);
            if (--it->queueCount == 0)
                plan.erase(it);
            computeQueue.Family = VK_QUEUE_FAMILY_IGNORED;
            info.queueCreateInfoCount = static_cast<std::uint32_t>(plan.size());
            result = vk.vkCreateDevice(physicalDevice, &info, nullptr, &device);
        }
        if (result != VK_SUCCESS && independent)
        {
            independent = false;
            plan.front().queueCount = 1;
            info.queueCreateInfoCount = 1;
            result = vk.vkCreateDevice(physicalDevice, &info, nullptr, &device);
        }
        if (result != VK_SUCCESS)
        {
            failure = std::format("vkCreateDevice failed with {}", static_cast<int>(result));
            return false;
        }
        if (!vk.LoadDeviceFunctions(device))
        {
            failure = "the Vulkan driver lacks device functions";
            return false;
        }
        if (surface && !vk.LoadSwapchainFunctions(device))
        {
            LogLine("vulkan: swapchain functions missing, rendering offscreen");
            vk.vkDestroySurfaceKHR(instance, surface, nullptr);
            surface = VK_NULL_HANDLE;
        }
        if (pushDescriptors && !vk.LoadPushDescriptorFunctions(device))
        {
            pushDescriptors = false;
        }
        vk.vkGetDeviceQueue(device, queueFamily, 0, &queue);
        if (independent && computeQueue.Family != VK_QUEUE_FAMILY_IGNORED)
            vk.vkGetDeviceQueue(device, computeQueue.Family, computeQueueIndex, &computeQueue.Handle);
        if (independent && separatePresentation)
        {
            queues.Drawing.Handle = queue;
            vk.vkGetDeviceQueue(device, queues.Presenting.Family, presentQueueIndex, &queues.Presenting.Handle);
            vk.vkGetDeviceQueue(device, queues.Acquisition.Family, acquireQueueIndex, &queues.Acquisition.Handle);
        }
        FindHDRFormat();
        return true;
    }

    bool VulkanRenderer::CreateFrameSlots(std::string& failure)
    {
        const VulkanLoader& vk = *vulkan;
        const VkSemaphoreTypeCreateInfo timelineInfo{
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO,
            .semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE,
            .initialValue = 0,
        };
        const VkSemaphoreCreateInfo semaphore{ .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, .pNext = &timelineInfo };
        if (vk.vkCreateSemaphore(device, &semaphore, nullptr, &timeline) != VK_SUCCESS)
        {
            failure = "creating the frame timeline failed";
            return false;
        }
        for (FrameSlot& slot : slots)
        {
            const VkCommandPoolCreateInfo pool{
                .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                .flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT,
                .queueFamilyIndex = queueFamily,
            };
            if (vk.vkCreateCommandPool(device, &pool, nullptr, &slot.Pool) != VK_SUCCESS)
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
            std::array<VkCommandBuffer, 2> commandBuffers{};
            if (vk.vkAllocateCommandBuffers(device, &allocate, commandBuffers.data()) != VK_SUCCESS)
            {
                failure = "allocating a command buffer failed";
                return false;
            }
            slot.Commands = commandBuffers[0];
            slot.Uploads = commandBuffers[1];
            const VkSemaphoreCreateInfo binary{ .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
            if (surface && vk.vkCreateSemaphore(device, &binary, nullptr, &slot.Acquired) != VK_SUCCESS)
            {
                failure = "creating a semaphore failed";
                return false;
            }
        }
        // Frame timing, where the graphics queue keeps timestamps; frames go untimed otherwise.
        std::uint32_t familyCount = 0;
        vk.vkGetPhysicalDeviceQueueFamilyProperties(physicalDevice, &familyCount, nullptr);
        std::vector<VkQueueFamilyProperties> families(familyCount);
        vk.vkGetPhysicalDeviceQueueFamilyProperties(physicalDevice, &familyCount, families.data());
        VkPhysicalDeviceProperties properties;
        vk.vkGetPhysicalDeviceProperties(physicalDevice, &properties);
        const std::uint32_t validBits = queueFamily < familyCount ? families[queueFamily].timestampValidBits : 0;
        if (validBits && properties.limits.timestampPeriod > 0)
        {
            const VkQueryPoolCreateInfo pool{
                .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
                .queryType = VK_QUERY_TYPE_TIMESTAMP,
                .queryCount = FramesInFlight * TimestampCount,
            };
            if (vk.vkCreateQueryPool(device, &pool, nullptr, &timestamps) == VK_SUCCESS)
            {
                timestampMask = validBits >= 64 ? ~0ull : (1ull << validBits) - 1;
                timestampPeriod = properties.limits.timestampPeriod;
                capabilities.FrameTiming = true;
            }
            else
            {
                timestamps = VK_NULL_HANDLE;
                LogLine("vulkan: frame timing off: vkCreateQueryPool failed");
            }
        }
        return true;
    }

    void VulkanRenderer::WriteTimestamp(VkCommandBuffer commands, Timestamp which, VkPipelineStageFlagBits stage)
    {
        if (!timestamps)
            return;
        FrameSlot& slot = *frame;
        const auto index = static_cast<std::uint32_t>(&slot - slots.data()) * TimestampCount + which;
        vulkan->vkCmdWriteTimestamp(commands, stage, timestamps, index);
        slot.Timestamps |= 1u << which;
    }

    void VulkanRenderer::MeasureFrame(FrameSlot& slot)
    {
        const std::uint32_t written = std::exchange(slot.Timestamps, 0u);
        if (!timestamps || !(written & (1u << FrameEnd)) || !(written & (1u << FrameStart)))
            return;
        const VulkanLoader& vk = *vulkan;
        const auto first = static_cast<std::uint32_t>(&slot - slots.data()) * TimestampCount;
        std::array<std::uint64_t, TimestampCount> ticks{};
        // The slot has completed, so no read waits. The upload entry is read only where written.
        const bool uploads = (written & (1u << UploadStart)) != 0;
        const std::uint32_t from = uploads ? UploadStart : FrameStart;
        if (vk.vkGetQueryPoolResults(device, timestamps, first + from, TimestampCount - from, sizeof(std::uint64_t) * (TimestampCount - from), ticks.data() + from, sizeof(std::uint64_t), VK_QUERY_RESULT_64_BIT) != VK_SUCCESS)
            return;
        // Ticks wrap at the mask: a difference past half of it runs backwards.
        const auto after = [this](std::uint64_t later, std::uint64_t earlier)
        {
            return ((later - earlier) & timestampMask) <= timestampMask / 2;
        };
        const std::uint64_t end = ticks[FrameEnd] & timestampMask;
        std::uint64_t start = ticks[FrameStart] & timestampMask;
        if (uploads && after(start, ticks[UploadStart] & timestampMask))
            start = ticks[UploadStart] & timestampMask;
        if (lastFrameEnd && after(lastFrameEnd, start))
            start = lastFrameEnd;
        lastFrameEnd = end;
        if (!after(end, start))
            return;
        const double nanoseconds = static_cast<double>((end - start) & timestampMask) * timestampPeriod;
        // A frame past a second is a stall, such as a load, not the frame's cost.
        if (nanoseconds < 1e9)
            ReportFrameTime(std::chrono::nanoseconds(static_cast<std::int64_t>(nanoseconds)));
    }

    std::uint32_t VulkanRenderer::MemoryType(std::uint32_t allowed, VkMemoryPropertyFlags wanted) const
    {
        for (std::uint32_t i = 0; i < memoryProperties.memoryTypeCount; i++)
        {
            if ((allowed & (1u << i)) && (memoryProperties.memoryTypes[i].propertyFlags & wanted) == wanted)
            {
                return i;
            }
        }
        return std::numeric_limits<std::uint32_t>::max();
    }

    void VulkanRenderer::Fail(const char* operation, VkResult result)
    {
        if (!lost)
        {
            LogLine("vulkan: {} failed: {}; rendering stopped", operation, static_cast<int>(result));
        }
        lost = true;
    }

    void VulkanRenderer::LoseSurface()
    {
        const VulkanLoader& vk = *vulkan;
        LogLine("vulkan: surface lost, waiting for the window");
        WaitForPresentation();
        DestroySwapchain();
        vk.vkDestroySurfaceKHR(instance, surface, nullptr);
        surface = VK_NULL_HANDLE;
        surfaceLost = true;
    }

    bool VulkanRenderer::RestoreSurface()
    {
        if (!surfaceLost)
            return false;
        surfaceGeneration = window->GetSurfaceGeneration();
        if (!surfaceGeneration || !window->HasSurface())
        {
            return false;
        }
        const VulkanLoader& vk = *vulkan;
        surface = window->CreateVulkanSurface(instance);
        VkBool32 supported = VK_FALSE;
        if (surface && (vk.vkGetPhysicalDeviceSurfaceSupportKHR(physicalDevice, queueFamily, surface, &supported) != VK_SUCCESS || !supported))
        {
            vk.vkDestroySurfaceKHR(instance, surface, nullptr);
            surface = VK_NULL_HANDLE;
        }
        if (!surface)
        {
            return false;
        }
        LogLine("vulkan: surface restored");
        surfaceLost = false;
        swapchainStale = true;
        return true;
    }

    void VulkanRenderer::CreateTarget(TargetHandle handle, const TargetDescription& description)
    {
        if (lost || VulkanFormat(description.PixelFormat) == VK_FORMAT_UNDEFINED)
            return;
        Target target{};
        target.Description = description;
        if (const VkResult result = AllocateAttachment(target, description, VK_SAMPLE_COUNT_1_BIT); result != VK_SUCCESS)
        {
            DestroyTargetResources(target);
            Fail("allocate render target", result);
            return;
        }
        const auto count = description.Samples;
        target.Description.Samples = 1;
        if (count > 1 && !(count & (count - 1)) && (capabilities.SampleCounts & count))
        {
            const VkResult result = AllocateAttachment(target.Raster, description, static_cast<VkSampleCountFlagBits>(count));
            if (result == VK_SUCCESS)
                target.Description.Samples = count;
            else
            {
                DestroyAttachment(target.Raster);
                LogLine("vulkan: {}x raster attachment allocation failed ({}), retaining single sample target", count, static_cast<int>(result));
            }
        }
        targets.insert_or_assign(handle.Value, target);
    }

    VkResult VulkanRenderer::AllocateAttachment(Attachment& target, const TargetDescription& description, VkSampleCountFlagBits samples)
    {
        const VulkanLoader& vk = *vulkan;
        const VkFormat format = VulkanFormat(description.PixelFormat);
        VkImageUsageFlags usage = IsDepth(description.PixelFormat) ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        if (IsDepth(description.PixelFormat) && (sampledDepthCounts & samples))
            usage |= VK_IMAGE_USAGE_SAMPLED_BIT;
        if (samples == VK_SAMPLE_COUNT_1_BIT)
            usage |= VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        const VkImageCreateInfo image{
            .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
            .imageType = VK_IMAGE_TYPE_2D,
            .format = format,
            .extent = { description.Size.Width, description.Size.Height, 1 },
            .mipLevels = 1,
            .arrayLayers = 1,
            .samples = samples,
            .tiling = VK_IMAGE_TILING_OPTIMAL,
            .usage = usage,
            .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
            .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        };
        if (const VkResult result = vk.vkCreateImage(device, &image, nullptr, &target.Image); result != VK_SUCCESS)
        {
            return result;
        }
        VkMemoryRequirements requirements;
        vk.vkGetImageMemoryRequirements(device, target.Image, &requirements);
        std::uint32_t type = MemoryType(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (type == std::numeric_limits<std::uint32_t>::max())
        {
            type = MemoryType(requirements.memoryTypeBits, 0);
        }
        const VkMemoryAllocateInfo allocate{
            .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
            .allocationSize = requirements.size,
            .memoryTypeIndex = type,
        };
        if (const VkResult result = vk.vkAllocateMemory(device, &allocate, nullptr, &target.Memory); result != VK_SUCCESS)
        {
            return result;
        }
        if (const VkResult result = vk.vkBindImageMemory(device, target.Image, target.Memory, 0); result != VK_SUCCESS)
            return result;
        const VkImageViewCreateInfo view{
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .image = target.Image,
            .viewType = VK_IMAGE_VIEW_TYPE_2D,
            .format = format,
            .subresourceRange = { Aspects(description.PixelFormat), 0, 1, 0, 1 },
        };
        if (const VkResult result = vk.vkCreateImageView(device, &view, nullptr, &target.View); result != VK_SUCCESS)
        {
            return result;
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
            if (const VkResult result = vk.vkCreateImageView(device, &depthView, nullptr, &target.SampleView); result != VK_SUCCESS)
            {
                target.SampleView = VK_NULL_HANDLE;
                return result;
            }
        }
        return VK_SUCCESS;
    }

    void VulkanRenderer::DestroyTarget(TargetHandle handle)
    {
        const auto it = targets.find(handle.Value);
        if (it == targets.end())
        {
            return;
        }
        const TargetHandle copy = it->second.Copy;
        // The frame being recorded, and those in flight, may still use it.
        Defer([this, target = it->second]() mutable
        {
            DestroyTargetResources(target);
        });
        targets.erase(it);
        if (copy)
        {
            DestroyTarget(copy);
        }
    }

    void VulkanRenderer::DestroyTargetResources(Target& target)
    {
        DestroyAttachment(target.Raster);
        DestroyAttachment(target);
    }

    void VulkanRenderer::DestroyAttachment(Attachment& target)
    {
        const VulkanLoader& vk = *vulkan;
        if (target.StencilView)
            vk.vkDestroyImageView(device, target.StencilView, nullptr);
        if (target.SampleView && target.SampleView != target.View)
        {
            vk.vkDestroyImageView(device, target.SampleView, nullptr);
        }
        if (target.View)
        {
            vk.vkDestroyImageView(device, target.View, nullptr);
        }
        if (target.Image)
        {
            vk.vkDestroyImage(device, target.Image, nullptr);
        }
        if (target.Memory)
        {
            vk.vkFreeMemory(device, target.Memory, nullptr);
        }
        target = {};
    }

    void VulkanRenderer::Defer(std::function<void()> destroy)
    {
        deferred.push_back({ submitted + 1, std::move(destroy) });
    }

    void VulkanRenderer::ReleaseFinished()
    {
        std::uint64_t finished = 0;
        vulkan->vkGetSemaphoreCounterValue(device, timeline, &finished);
        std::erase_if(deferred, [&](Deferred& pending)
        {
            if (pending.Completion > finished)
            {
                return false;
            }
            pending.Destroy();
            return true;
        });
    }

    void VulkanRenderer::Transition(Target& target, VkImageLayout layout)
    {
        // Every use waits for the one before, layout change or not, so that one pass's
        // writes are seen by the next pass into the same target.
        const LayoutUse before = GetLayoutUse(target.Layout, capabilities.Compute);
        const LayoutUse after = GetLayoutUse(layout, capabilities.Compute);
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
            .subresourceRange = { Aspects(target.Description.PixelFormat), 0, 1, 0, 1 },
        };
        const VkDependencyInfo dependency{
            .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
            .imageMemoryBarrierCount = 1,
            .pImageMemoryBarriers = &barrier,
        };
        vulkan->vkCmdPipelineBarrier2(frame->Commands, &dependency);
        target.Layout = layout;
    }

    void VulkanRenderer::Transition(VkCommandBuffer commands, VkImage image, VkImageSubresourceRange range, VkImageLayout from, VkImageLayout to)
    {
        const LayoutUse before = GetLayoutUse(from, capabilities.Compute);
        const LayoutUse after = GetLayoutUse(to, capabilities.Compute);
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
        vulkan->vkCmdPipelineBarrier2(commands, &dependency);
    }

    void VulkanRenderer::BeginFrame(const FrameInfo&)
    {
        EnsureFrame();
    }

    bool VulkanRenderer::EnsureFrame()
    {
        if (lost)
        {
            return false;
        }
        if (frame)
        {
            return true;
        }
        const VulkanLoader& vk = *vulkan;
        FrameSlot& slot = slots[GetFrameIndex() % FramesInFlight];
        if (slot.Completion)
        {
            const VkSemaphoreWaitInfo wait{
                .sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO,
                .semaphoreCount = 1,
                .pSemaphores = &timeline,
                .pValues = &slot.Completion,
            };
            if (const VkResult result = vk.vkWaitSemaphores(device, &wait, std::numeric_limits<std::uint64_t>::max()); result != VK_SUCCESS)
            {
                Fail("vkWaitSemaphores", result);
                return false;
            }
        }
        MeasureFrame(slot);
        frame = &slot;
        ReleaseFinished();
        vk.vkResetCommandPool(device, slot.Pool, 0);
        slot.UploadsBegun = false;
        slot.Consumers = 0;
        slot.StreamBlockIndex = 0;
        slot.StreamUsed = 0;
        for (const VkDescriptorPool pool : slot.DescriptorPools)
        {
            vk.vkResetDescriptorPool(device, pool, 0);
        }
        slot.DescriptorPoolIndex = 0;
        slot.DescriptorSets.clear();
        slot.UniformSets.clear();
        boundPipeline = VK_NULL_HANDLE;
        pushed.reset();
        boundTextureSet = VK_NULL_HANDLE;
        lastUniformKey = {};
        lastUniformSet = VK_NULL_HANDLE;
        boundUniformSet = VK_NULL_HANDLE;
        vertexUniforms = {};
        fragmentUniforms = {};
        const VkCommandBufferBeginInfo begin{
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
            .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
        };
        if (const VkResult result = vk.vkBeginCommandBuffer(slot.Commands, &begin); result != VK_SUCCESS)
        {
            Fail("vkBeginCommandBuffer", result);
            return false;
        }
        // These commands run first on the queue after any uploads, also once split around compute work;
        // the end entry is reset here too, as the frame's last commands may be inside rendering.
        if (timestamps)
            vk.vkCmdResetQueryPool(slot.Commands, timestamps, static_cast<std::uint32_t>(&slot - slots.data()) * TimestampCount + FrameStart, 2);
        WriteTimestamp(slot.Commands, FrameStart, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT);
        return true;
    }

    void VulkanRenderer::BeginPass(const PassInfo& begun)
    {
        if (lost || !frame)
        {
            return;
        }
        pass = begun;
        BeginRendering();
    }

    void VulkanRenderer::BeginRendering()
    {
        std::array<VkRenderingAttachmentInfo, 2> colors{ { { .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO }, { .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO } } };
        VkRenderingAttachmentInfo depth{ .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
        const auto find = [this](TargetHandle handle) -> Target*
        {
            const auto it = targets.find(handle.Value);
            return it == targets.end() ? nullptr : &it->second;
        };
        auto* output = find(pass->Color);
        auto* zeta = find(pass->Depth);
        auto* material = output ? find(pass->Material) : nullptr;
        const bool hasColor = output != nullptr;
        const bool hasDepth = zeta != nullptr;
        const bool hasStencil = zeta && zeta->Description.PixelFormat == Format::Depth24Stencil8;
        rasterSamples = 1;
        if (output)
            rasterSamples = output->Description.Samples;
        if (zeta)
            rasterSamples = !output || zeta->Description.Samples == rasterSamples ? zeta->Description.Samples : 1;
        if (material && (material->Description.Samples != rasterSamples || material->Description.Size.Width < pass->Size.Width || material->Description.Size.Height < pass->Size.Height))
            material = nullptr;
        attachmentFormat = output ? output->Description.PixelFormat : Format::Unknown;
        materialFormat = material ? material->Description.PixelFormat : Format::Unknown;
        const auto bind = [this](Target& target, VkRenderingAttachmentInfo& info, VkImageLayout layout, VkResolveModeFlagBits mode)
        {
            Transition(target, layout);
            info.imageView = target.View;
            info.imageLayout = layout;
            info.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
            info.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            if (rasterSamples > 1)
            {
                auto& raster = target.Raster;
                Transition(frame->Commands, raster.Image, { Aspects(target.Description.PixelFormat), 0, 1, 0, 1 }, raster.Layout, layout);
                raster.Layout = layout;
                info.imageView = raster.View;
                info.resolveMode = mode;
                info.resolveImageView = target.View;
                info.resolveImageLayout = layout;
            }
        };
        if (output)
            bind(*output, colors[0], VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_RESOLVE_MODE_AVERAGE_BIT);
        if (material)
            bind(*material, colors[1], VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_RESOLVE_MODE_AVERAGE_BIT);
        if (zeta)
            bind(*zeta, depth, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_RESOLVE_MODE_SAMPLE_ZERO_BIT);
        const VkRenderingInfo renderingInfo{
            .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
            .renderArea = { { 0, 0 }, { pass->Size.Width, pass->Size.Height } },
            .layerCount = 1,
            .colorAttachmentCount = hasColor ? (material ? 2u : 1u) : 0u,
            .pColorAttachments = hasColor ? colors.data() : nullptr,
            .pDepthAttachment = hasDepth ? &depth : nullptr,
            .pStencilAttachment = hasStencil ? &depth : nullptr,
        };
        vulkan->vkCmdBeginRendering(frame->Commands, &renderingInfo);
        rendering = true;
    }

    void VulkanRenderer::SuspendRendering()
    {
        if (rendering)
        {
            vulkan->vkCmdEndRendering(frame->Commands);
            rendering = false;
        }
    }

    void VulkanRenderer::ResumeRendering()
    {
        if (pass && !rendering)
        {
            BeginRendering();
        }
    }

    VulkanRenderer::Target* VulkanRenderer::CopyOf(Target& target)
    {
        target.Group = 0;
        if (!target.Copy)
        {
            target.Copy = TargetHandle{ nextInternal++ };
            auto description = target.Description;
            description.Samples = 1;
            CreateTarget(target.Copy, description);
        }
        const auto it = targets.find(target.Copy.Value);
        if (it == targets.end())
        {
            return nullptr;
        }
        Target& copy = it->second;
        SuspendRendering();
        Transition(target, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        Transition(copy, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        const VkImageSubresourceLayers layers{ Aspects(target.Description.PixelFormat), 0, 0, 1 };
        const VkImageCopy region{
            .srcSubresource = layers,
            .dstSubresource = layers,
            .extent = { target.Description.Size.Width, target.Description.Size.Height, 1 },
        };
        vulkan->vkCmdCopyImage(frame->Commands, target.Image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, copy.Image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        Transition(copy, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        return &copy;
    }

    void VulkanRenderer::Clear(const PassInfo& clearPass, const ClearValues& values)
    {
        if (lost || !frame || !rendering)
        {
            return;
        }
        std::array<VkClearAttachment, 2> attachments{};
        std::uint32_t count = 0;
        if (values.Color && clearPass.Color && targets.contains(clearPass.Color.Value))
        {
            VkClearAttachment& color = attachments[count++];
            color.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            color.colorAttachment = 0;
            std::copy(std::begin(values.ColorValue), std::end(values.ColorValue), color.clearValue.color.float32);
        }
        if ((values.Depth || values.Stencil) && clearPass.Depth)
        {
            const auto it = targets.find(clearPass.Depth.Value);
            if (it != targets.end())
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
        const std::int64_t right = std::min<std::int64_t>(std::int64_t(values.Area.X) + values.Area.Width, clearPass.Size.Width);
        const std::int64_t bottom = std::min<std::int64_t>(std::int64_t(values.Area.Y) + values.Area.Height, clearPass.Size.Height);
        if (count == 0 || right <= left || bottom <= top)
        {
            return;
        }
        const VkClearRect rect{
            .rect = { { static_cast<std::int32_t>(left), static_cast<std::int32_t>(top) }, { static_cast<std::uint32_t>(right - left), static_cast<std::uint32_t>(bottom - top) } },
            .baseArrayLayer = 0,
            .layerCount = 1,
        };
        vulkan->vkCmdClearAttachments(frame->Commands, count, attachments.data(), 1, &rect);
    }

    void VulkanRenderer::EndPass(const PassInfo&)
    {
        if (lost || !frame)
        {
            return;
        }
        SuspendRendering();
        pass.reset();
    }

    void VulkanRenderer::FindHDRFormat()
    {
        const VulkanLoader& vk = *vulkan;
        if (!surface || !colourSpaces)
        {
            return;
        }
        std::uint32_t count = 0;
        vk.vkGetPhysicalDeviceSurfaceFormatsKHR(physicalDevice, surface, &count, nullptr);
        std::vector<VkSurfaceFormatKHR> formats(count);
        vk.vkGetPhysicalDeviceSurfaceFormatsKHR(physicalDevice, surface, &count, formats.data());
        // Frames are encoded into an RGB10A2 target and blitted, so either order of the
        // channels shows them.
        for (const VkFormat wanted : { VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_FORMAT_A2R10G10B10_UNORM_PACK32 })
        {
            if (std::ranges::any_of(formats, [&](const VkSurfaceFormatKHR& format)
            {
                return format.format == wanted && format.colorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT;
            }))
            {
                hdrFormat = wanted;
                capabilities.HDROutput = true;
                LogLine("vulkan: HDR10 available");
                return;
            }
        }
    }

    bool VulkanRenderer::UpdateSwapchain()
    {
        const VulkanLoader& vk = *vulkan;
        const platform::PixelSize windowSize = window->GetPixelSize();
        if (windowSize.Width == 0 || windowSize.Height == 0)
        {
            return false;
        }
        if (swapchain && !swapchainStale && !swapchainSurface.Review && windowSize == swapchainSurface.Window)
        {
            return true;
        }
        VkSurfaceCapabilitiesKHR surfaceCapabilities;
        const auto status = vk.vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physicalDevice, surface, &surfaceCapabilities);
        if (status == VK_ERROR_SURFACE_LOST_KHR)
            LoseSurface();
        if (status != VK_SUCCESS || (surfaceCapabilities.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT) == 0)
        {
            return false;
        }
        // Images are blitted to, which cannot rotate them: where the display is turned from
        // its panel, as a phone's is in landscape, they are made as the window is, and the
        // system turns them as it shows them.
        const VkSurfaceTransformFlagBitsKHR transform = (surfaceCapabilities.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR) ? VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR : surfaceCapabilities.currentTransform;
        VkExtent2D extent = surfaceCapabilities.currentExtent;
        if (extent.width == std::numeric_limits<std::uint32_t>::max())
        {
            extent.width = std::clamp(windowSize.Width, surfaceCapabilities.minImageExtent.width, surfaceCapabilities.maxImageExtent.width);
            extent.height = std::clamp(windowSize.Height, surfaceCapabilities.minImageExtent.height, surfaceCapabilities.maxImageExtent.height);
        }
        else if ((extent.width > extent.height) != (windowSize.Width > windowSize.Height) && extent.width != extent.height)
        {
            // A current extent given as the panel is turned, not as the window is.
            std::swap(extent.width, extent.height);
        }
        if (extent.width == 0 || extent.height == 0)
        {
            return false;
        }
        // A landscape surface can stay suboptimal while the compositor rotates
        // the images. Recreating the same chain would discard interpolation history.
        if (swapchain && swapchainSurface.Matches(extent, transform, swapchainStale))
        {
            swapchainSurface.Window = windowSize;
            swapchainSurface.Review = false;
            return true;
        }
        // Either enumeration call can race a surface replacement. A failed
        // query must not be mistaken for a permanent lack of format support.
        const auto enumerate = [&](auto query, auto& values)
        {
            std::uint32_t count = 0;
            auto result = query(physicalDevice, surface, &count, nullptr);
            if (result == VK_SUCCESS && count)
            {
                values.resize(count);
                result = query(physicalDevice, surface, &count, values.data());
            }
            if (result == VK_ERROR_SURFACE_LOST_KHR)
                LoseSurface();
            if (result != VK_SUCCESS || !count)
                return false;
            values.resize(count);
            return true;
        };
        if (swapchainFormat == VK_FORMAT_UNDEFINED)
        {
            std::vector<VkSurfaceFormatKHR> formats;
            if (!enumerate(vk.vkGetPhysicalDeviceSurfaceFormatsKHR, formats))
                return false;
            // The title's image is already in display encoding, so a UNORM image shows
            // it as the console would; both of these can be blitted to on every device.
            for (const VkFormat wanted : { VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM })
            {
                if (std::ranges::any_of(formats, [&](const VkSurfaceFormatKHR& format)
                {
                    return format.format == wanted && format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
                }))
                {
                    swapchainFormat = wanted;
                    break;
                }
            }
            if (swapchainFormat == VK_FORMAT_UNDEFINED)
            {
                LogLine("vulkan: no 8-bit UNORM surface format, rendering offscreen");
                WaitForPresentation();
                DestroySwapchain();
                vk.vkDestroySurfaceKHR(instance, surface, nullptr);
                surface = VK_NULL_HANDLE;
                return false;
            }
        }

        // FIFO is the one mode every device has, and paces frames to the display; unpaced,
        // frames are shown at once where the device can, or else replace the one waiting.
        VkPresentModeKHR chosenMode = VK_PRESENT_MODE_FIFO_KHR;
        if (!paced)
        {
            std::vector<VkPresentModeKHR> modes;
            if (!enumerate(vk.vkGetPhysicalDeviceSurfacePresentModesKHR, modes))
                return false;
            for (const VkPresentModeKHR wanted : { VK_PRESENT_MODE_IMMEDIATE_KHR, VK_PRESENT_MODE_MAILBOX_KHR })
            {
                if (std::ranges::contains(modes, wanted))
                {
                    chosenMode = wanted;
                    break;
                }
            }
        }
        if (chosenMode != presentMode)
        {
            LogLine("vulkan: present mode {1} ({0})", chosenMode == VK_PRESENT_MODE_FIFO_KHR ? "vsync" : "unpaced", static_cast<int>(chosenMode));
            presentMode = chosenMode;
        }
        const VkSwapchainKHR old = (presenter || requestedPresenter) ? VK_NULL_HANDLE : swapchain;
        const std::uint32_t imageCount = surfaceCapabilities.maxImageCount ? std::min(surfaceCapabilities.minImageCount + 1, surfaceCapabilities.maxImageCount) : surfaceCapabilities.minImageCount + 1;
        const VkSwapchainCreateInfoKHR info{
            .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
            .surface = surface,
            .minImageCount = imageCount,
            .imageFormat = hdr10 ? hdrFormat : swapchainFormat,
            .imageColorSpace = hdr10 ? VK_COLOR_SPACE_HDR10_ST2084_EXT : VK_COLOR_SPACE_SRGB_NONLINEAR_KHR,
            .imageExtent = extent,
            .imageArrayLayers = 1,
            .imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT,
            .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
            .preTransform = transform,
            .compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
            .presentMode = presentMode,
            .clipped = VK_TRUE,
            .oldSwapchain = old,
        };
        // Recreating is rare: wait until nothing uses the old images or semaphores.
        WaitForPresentation();
        if (presenter || requestedPresenter)
            DestroySwapchain();
        if (requestedPresenter)
        {
            swapchain = requestedPresenter->Open(info, queues, functions);
            if (swapchain)
                presenter = requestedPresenter;
            else
                requestedPresenter = nullptr;
        }
        if (!presenter)
        {
            presenterOwner = nullptr;
            VkSwapchainKHR created = VK_NULL_HANDLE;
            const VkResult result = vk.vkCreateSwapchainKHR(device, &info, nullptr, &created);
            DestroySwapchain();
            if (result != VK_SUCCESS)
            {
                if (result == VK_ERROR_SURFACE_LOST_KHR)
                    LoseSurface();
                else
                    LogLine("vulkan: vkCreateSwapchainKHR failed: {}", static_cast<int>(result));
                return false;
            }
            swapchain = created;
            functions = { vk.vkGetSwapchainImagesKHR, vk.vkAcquireNextImageKHR, vk.vkQueuePresentKHR };
        }
        swapchainSurface = { windowSize, extent, transform };
        swapchainStale = false;
        std::uint32_t count = 0;
        functions.Images(device, swapchain, &count, nullptr);
        std::vector<VkImage> images(count);
        functions.Images(device, swapchain, &count, images.data());
        const VkSemaphoreCreateInfo binary{ .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
        for (const VkImage image : images)
        {
            SwapchainImage entry{ .Image = image };
            vk.vkCreateSemaphore(device, &binary, nullptr, &entry.Rendered);
            swapchainImages.push_back(entry);
        }
        return true;
    }

    void VulkanRenderer::DestroySwapchain()
    {
        const VulkanLoader& vk = *vulkan;
        for (const SwapchainImage& image : swapchainImages)
        {
            vk.vkDestroySemaphore(device, image.Rendered, nullptr);
        }
        swapchainImages.clear();
        if (swapchain)
        {
            if (presenter)
                presenter->Close();
            else
                vk.vkDestroySwapchainKHR(device, swapchain, nullptr);
            presenter = nullptr;
            functions = {};
            swapchain = VK_NULL_HANDLE;
        }
    }

    void VulkanRenderer::RecordPresentation(Target* source, float aspect, const SwapchainImage& image)
    {
        const VulkanLoader& vk = *vulkan;
        VkCommandBuffer commands = frame->Commands;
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
        const auto output = swapchainSurface.Extent;
        const auto region = source ? vulkan::PictureBlit(source->Description.Size, output, aspect) : VkImageBlit{};
        // A full blit overwrites the entire acquired image. Only borders or
        // a frame without a source need a clear before presentation.
        if (!source || !vulkan::CoversOutput(region, output))
        {
            const VkClearColorValue black{};
            vk.vkCmdClearColorImage(commands, image.Image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &color);
            if (source)
                barrier(VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        }
        if (source)
        {
            Transition(*source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            vk.vkCmdBlitImage(commands, source->Image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image.Image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region, VK_FILTER_LINEAR);
        }
        barrier(VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, functions.FinalLayout, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE);
    }

    void VulkanRenderer::Present(const PresentInfo& present)
    {
        if (lost || !frame)
        {
            return;
        }
        Target* source = nullptr;
        if (const auto it = targets.find(present.Source.Value); it != targets.end())
        {
            source = &it->second;
        }

        if (present.VerticalSync != paced)
        {
            // A new swapchain, in the other present mode.
            paced = present.VerticalSync;
            swapchainStale = true;
        }
        if (present.HDR10 != hdr10 && (!present.HDR10 || hdrFormat != VK_FORMAT_UNDEFINED))
        {
            // A new swapchain, in the other colour space.
            hdr10 = present.HDR10;
            swapchainStale = true;
            LogLine("vulkan: output {}", hdr10 ? "HDR10" : "SDR");
        }

        // Acquire an image to present into, where there is a window to show it in and the
        // frame is to be shown.
        std::optional<std::uint32_t> imageIndex;
        // Android can replace the native window without changing its size or
        // returning a Vulkan error. Retire the old chain before the next acquire.
        if (surface && surfaceGeneration != window->GetSurfaceGeneration())
            LoseSurface();
        if (present.Shown && !surface)
        {
            RestoreSurface();
        }
        if (present.Shown && surface && UpdateSwapchain())
        {
            std::uint32_t index = 0;
            // Recheck the window after a bounded wait if the compositor stops
            // handing out images. An external presenter owns its acquire policy.
            constexpr std::uint64_t AcquireTimeout = 100'000'000;
            const auto timeout = presenter ? std::numeric_limits<std::uint64_t>::max() : AcquireTimeout;
            const VkResult acquired = functions.Acquire(device, swapchain, timeout, frame->Acquired, VK_NULL_HANDLE, &index);
            if (acquired == VK_SUCCESS || acquired == VK_SUBOPTIMAL_KHR)
            {
                imageIndex = index;
                swapchainSurface.Review = acquired == VK_SUBOPTIMAL_KHR;
            }
            else if (acquired == VK_ERROR_OUT_OF_DATE_KHR)
            {
                swapchainStale = true;
            }
            else if (acquired == VK_ERROR_SURFACE_LOST_KHR)
            {
                LoseSurface();
            }
            else if (acquired != VK_TIMEOUT && acquired != VK_NOT_READY)
            {
                Fail("vkAcquireNextImageKHR", acquired);
                return;
            }
        }
        if (imageIndex)
        {
            if (presenter)
                presenter->Prepare(frame->Commands, present);
            RecordPresentation(source, present.Aspect, swapchainImages[*imageIndex]);
        }
        else if (source)
        {
            // Nothing to show it on: leave it ready to be copied from.
            Transition(*source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        }
        SubmitFrame(imageIndex);
    }

    void VulkanRenderer::SubmitFrame(std::optional<std::uint32_t> imageIndex)
    {
        const VulkanLoader& vk = *vulkan;
        WriteTimestamp(frame->Commands, FrameEnd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
        if (const VkResult result = vk.vkEndCommandBuffer(frame->Commands); result != VK_SUCCESS)
        {
            Fail("vkEndCommandBuffer", result);
            return;
        }
        std::array<VkCommandBufferSubmitInfo, 3> commands{};
        std::uint32_t commandCount = 0;
        for (const auto buffer : { frame->UploadsBegun ? frame->Uploads : VK_NULL_HANDLE, frame->Consumers ? frame->Before : VK_NULL_HANDLE })
        {
            if (!buffer)
                continue;
            if (const VkResult result = vk.vkEndCommandBuffer(buffer); result != VK_SUCCESS)
            {
                Fail("vkEndCommandBuffer", result);
                return;
            }
            commands[commandCount++] = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, .pNext = nullptr, .commandBuffer = buffer, .deviceMask = 0 };
        }
        const auto independent = frame->Consumers ? commandCount : 0u;
        commands[commandCount++] = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, .pNext = nullptr, .commandBuffer = frame->Commands, .deviceMask = 0 };
        std::array<VkSemaphoreSubmitInfo, 2> waits{};
        std::uint32_t waitCount = 0;
        if (imageIndex)
            waits[waitCount++] = { .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO, .pNext = nullptr, .semaphore = frame->Acquired, .value = 0, .stageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT, .deviceIndex = 0 };
        if (frame->Consumers)
        {
            if (const auto status = vk.vkEndCommandBuffer(frame->Compute); status != VK_SUCCESS)
            {
                Fail("vkEndCommandBuffer", status);
                return;
            }
            // Submit independent drawing before the compute work. Combining
            // both drawing batches can postpone the first until the join.
            VkSubmitInfo2 early{};
            early.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
            early.commandBufferInfoCount = independent;
            early.pCommandBufferInfos = commands.data();
            if (const auto status = vk.vkQueueSubmit2(queue, 1, &early, VK_NULL_HANDLE); status != VK_SUCCESS)
            {
                Fail("vkQueueSubmit2", status);
                return;
            }
            const VkCommandBufferSubmitInfo background = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, .pNext = nullptr, .commandBuffer = frame->Compute, .deviceMask = 0 };
            const VkSemaphoreSubmitInfo ready = { .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO, .pNext = nullptr, .semaphore = frame->Computed, .value = 0, .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, .deviceIndex = 0 };
            const VkSubmitInfo2 work{
                .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
                .pNext = nullptr,
                .flags = 0,
                .waitSemaphoreInfoCount = 0,
                .pWaitSemaphoreInfos = nullptr,
                .commandBufferInfoCount = 1,
                .pCommandBufferInfos = &background,
                .signalSemaphoreInfoCount = 1,
                .pSignalSemaphoreInfos = &ready,
            };
            if (const auto status = vk.vkQueueSubmit2(computeQueue.Handle, 1, &work, VK_NULL_HANDLE); status != VK_SUCCESS)
            {
                WaitForPresentation();
                Fail("vkQueueSubmit2", status);
                return;
            }
            waits[waitCount++] = { .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO, .pNext = nullptr, .semaphore = frame->Computed, .value = 0, .stageMask = frame->Consumers, .deviceIndex = 0 };
        }
        std::array<VkSemaphoreSubmitInfo, 2> signals{ {
            {
                .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
                .semaphore = timeline,
                .value = submitted + 1,
                .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
            },
        } };
        if (imageIndex)
        {
            signals[1] = {
                .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
                .semaphore = swapchainImages[*imageIndex].Rendered,
                .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
            };
        }
        VkSubmitInfo2 submit{};
        submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
        submit.waitSemaphoreInfoCount = waitCount;
        submit.pWaitSemaphoreInfos = waits.data();
        submit.commandBufferInfoCount = commandCount - independent;
        submit.pCommandBufferInfos = commands.data() + independent;
        submit.signalSemaphoreInfoCount = imageIndex ? 2u : 1u;
        submit.pSignalSemaphoreInfos = signals.data();
        if (const VkResult result = vk.vkQueueSubmit2(queue, 1, &submit, VK_NULL_HANDLE); result != VK_SUCCESS)
        {
            if (frame->Consumers)
                WaitForPresentation();
            Fail("vkQueueSubmit2", result);
            return;
        }
        frame->Completion = ++submitted;
        frame = nullptr;

        if (imageIndex)
        {
            const VkPresentInfoKHR info{
                .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
                .waitSemaphoreCount = 1,
                .pWaitSemaphores = &swapchainImages[*imageIndex].Rendered,
                .swapchainCount = 1,
                .pSwapchains = &swapchain,
                .pImageIndices = &*imageIndex,
            };
            const VkResult presented = functions.Present(queue, &info);
            if (presented == VK_SUBOPTIMAL_KHR && !presenter)
            {
                swapchainSurface.Review = true;
            }
            else if (presented == VK_SUBOPTIMAL_KHR || presented == VK_ERROR_OUT_OF_DATE_KHR)
            {
                // Older providers latch presentation errors until reopened.
                swapchainStale = true;
            }
            else if (presented == VK_ERROR_SURFACE_LOST_KHR)
            {
                LoseSurface();
            }
            else if (presented != VK_SUCCESS)
            {
                Fail("vkQueuePresentKHR", presented);
            }
        }
    }
}
