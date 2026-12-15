#include "render/vulkan/VulkanRenderer.hpp"

#include <algorithm>

namespace runner::render
{
    bool vulkan::Presentation::IsAvailable(Backend& backend) noexcept
    {
        auto* renderer = dynamic_cast<VulkanRenderer*>(&backend);
        return renderer && renderer->surface && renderer->queues.Acquisition.Handle && !renderer->lost;
    }

    bool vulkan::Presentation::Select(Backend& backend, PassObserver& owner, Presentation* provider) noexcept
    {
        auto* renderer = dynamic_cast<VulkanRenderer*>(&backend);
        if (!renderer || (renderer->presenterOwner && renderer->presenterOwner != &owner) || (provider && !IsAvailable(backend)))
            return false;
        if (renderer->requestedPresenter != provider)
        {
            renderer->requestedPresenter = provider;
            renderer->presenterOwner = provider || renderer->presenter ? &owner : nullptr;
            renderer->swapchainStale = true;
        }
        return true;
    }

    void VulkanRenderer::WaitForPresentation()
    {
        if (presenter)
            presenter->Drain();
        vulkan->vkDeviceWaitIdle(device);
    }

    void VulkanRenderer::ReleaseObserver(PassObserver& observer)
    {
        // A title may stop between its last draw and Present. Waiting on the device alone
        // cannot retire references still held in a recording command buffer.
        if (frame && !lost)
        {
            const bool resume = rendering;
            SuspendRendering();
            SubmitFrame(std::nullopt);
            if (EnsureFrame() && resume)
                ResumeRendering();
        }
        if (presenterOwner != &observer)
            return;
        requestedPresenter = nullptr;
        if (presenter)
        {
            WaitForPresentation();
            DestroySwapchain();
        }
        presenterOwner = nullptr;
    }

    std::vector<VkDeviceQueueCreateInfo> VulkanRenderer::PlanQueues()
    {
        static constexpr float Priorities[] = { 1.f, 1.f, 1.f, 1.f };
        std::vector<VkDeviceQueueCreateInfo> plan;
        const auto reserve = [&](std::uint32_t family) -> std::uint32_t
        {
            auto it = std::ranges::find(plan, family, &VkDeviceQueueCreateInfo::queueFamilyIndex);
            if (it == plan.end())
            {
                plan.push_back({ .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .pNext = nullptr, .flags = 0, .queueFamilyIndex = family, .queueCount = 1, .pQueuePriorities = Priorities });
                return 0;
            }
            return it->queueCount++;
        };
        reserve(queueFamily);
        if (!capabilities.Compute)
            return plan;

        const auto& vk = *vulkan;
        std::uint32_t count = 0;
        vk.vkGetPhysicalDeviceQueueFamilyProperties(physicalDevice, &count, nullptr);
        std::vector<VkQueueFamilyProperties> families(count);
        vk.vkGetPhysicalDeviceQueueFamilyProperties(physicalDevice, &count, families.data());
        --families[queueFamily].queueCount;
        const auto available = [&](std::uint32_t family, bool present)
        {
            const auto& properties = families[family];
            if (!properties.queueCount || !(properties.queueFlags & (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT)))
                return false;
            VkBool32 supported = VK_FALSE;
            return !present || (vk.vkGetPhysicalDeviceSurfaceSupportKHR(physicalDevice, family, surface, &supported) == VK_SUCCESS && supported);
        };
        // Presentation has priority over independent observer work.
        if (surface)
        {
            std::uint32_t presentation = queueFamily;
            if (!available(presentation, true))
            {
                for (presentation = 0; presentation < count && !available(presentation, true); ++presentation)
                {
                }
            }
            if (presentation < count)
            {
                --families[presentation].queueCount;
                for (std::uint32_t acquisition = 0; acquisition < count; ++acquisition)
                {
                    if (!available(acquisition, false))
                        continue;
                    queues.Drawing.Family = queueFamily;
                    queues.Presenting.Family = presentation;
                    queues.Acquisition.Family = acquisition;
                    presentQueueIndex = reserve(presentation);
                    acquireQueueIndex = reserve(acquisition);
                    --families[acquisition].queueCount;
                    separatePresentation = true;
                    break;
                }
                if (!separatePresentation)
                    ++families[presentation].queueCount;
            }
        }
        computeQueue.Family = VK_QUEUE_FAMILY_IGNORED;
        for (std::uint32_t family = 0; family < count; ++family)
        {
            if (!families[family].queueCount || !(families[family].queueFlags & VK_QUEUE_COMPUTE_BIT))
                continue;
            computeQueue.Family = family;
            if (!(families[family].queueFlags & VK_QUEUE_GRAPHICS_BIT))
                break;
        }
        if (computeQueue.Family != VK_QUEUE_FAMILY_IGNORED)
            computeQueueIndex = reserve(computeQueue.Family);
        return plan;
    }
}
