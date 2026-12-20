#include "render/vulkan/VulkanRenderer.hpp"

#include <utility>

namespace runner::render::vulkan
{
    std::array<std::uint32_t, 2> Pass::GetQueueFamilies() const noexcept
    {
        const auto& renderer = static_cast<const VulkanRenderer&>(*owner);
        const auto family = renderer.queueFamily;
        return { family, renderer.computeQueue.Handle ? renderer.computeQueue.Family : family };
    }

    VkCommandBuffer Pass::BeginAsync(VkPipelineStageFlags2 consumers) noexcept
    {
        auto& renderer = static_cast<VulkanRenderer&>(*owner);
        if (!consumers || !renderer.computeQueue.Handle || renderer.lost || renderer.pass || !renderer.frame || renderer.frame->Commands != Commands)
            return VK_NULL_HANDLE;
        auto& slot = *renderer.frame;
        if (slot.Consumers)
        {
            slot.Consumers |= consumers;
            return slot.Compute;
        }

        // The drawing timeline has retired both queues before slot reuse.
        const auto& vk = *renderer.vulkan;
        if (!slot.ComputePool)
        {
            const VkCommandPoolCreateInfo pool{
                .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                .pNext = nullptr,
                .flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT,
                .queueFamilyIndex = renderer.computeQueue.Family,
            };
            VkCommandPool handle = VK_NULL_HANDLE;
            if (vk.vkCreateCommandPool(Device, &pool, nullptr, &handle) != VK_SUCCESS)
                return VK_NULL_HANDLE;
            slot.ComputePool = handle;
        }
        if (!slot.Compute || !slot.Before)
        {
            VkCommandBufferAllocateInfo allocate{
                .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                .pNext = nullptr,
                .commandPool = slot.ComputePool,
                .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
                .commandBufferCount = 1,
            };
            if (!slot.Compute && vk.vkAllocateCommandBuffers(Device, &allocate, &slot.Compute) != VK_SUCCESS)
                return VK_NULL_HANDLE;
            allocate.commandPool = slot.Pool;
            if (!slot.Before && vk.vkAllocateCommandBuffers(Device, &allocate, &slot.Before) != VK_SUCCESS)
                return VK_NULL_HANDLE;
        }
        if (!slot.Computed)
        {
            const VkSemaphoreCreateInfo binary{ .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, .pNext = nullptr, .flags = 0 };
            VkSemaphore ready = VK_NULL_HANDLE;
            if (vk.vkCreateSemaphore(Device, &binary, nullptr, &ready) != VK_SUCCESS)
                return VK_NULL_HANDLE;
            slot.Computed = ready;
        }
        const VkCommandBufferBeginInfo begin{
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
            .pNext = nullptr,
            .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
            .pInheritanceInfo = nullptr,
        };
        if (vk.vkResetCommandPool(Device, slot.ComputePool, 0) != VK_SUCCESS || vk.vkBeginCommandBuffer(slot.Compute, &begin) != VK_SUCCESS)
            return VK_NULL_HANDLE;
        // A stage wait may stall the entire submission. Keep earlier drawing
        // in its own batch and use a fresh command buffer for the consumers.
        if (vk.vkBeginCommandBuffer(slot.Before, &begin) != VK_SUCCESS)
            return VK_NULL_HANDLE;
        std::swap(slot.Before, slot.Commands);
        Commands = slot.Commands;
        renderer.boundPipeline = VK_NULL_HANDLE;
        renderer.boundTextureSet = VK_NULL_HANDLE;
        renderer.boundUniformSet = VK_NULL_HANDLE;
        renderer.pushed.reset();
        slot.Consumers = consumers;
        return slot.Compute;
    }

    std::uint32_t Pass::GetAPIVersion() const noexcept
    {
        return static_cast<const VulkanRenderer&>(*owner).apiVersion;
    }

    bool Pass::HasLinearDerivatives() const noexcept
    {
        return static_cast<const VulkanRenderer&>(*owner).linearDerivatives;
    }

    std::optional<Pass> Pass::Open(Backend& backend, const PassInfo& ended, bool readColour)
    {
        auto* renderer = dynamic_cast<VulkanRenderer*>(&backend);
        if (!renderer || renderer->lost || !renderer->frame || renderer->pass)
            return {};
        const auto output = renderer->targets.find(ended.Color.Value);
        if (output == renderer->targets.end() || output->second.Description.Size != ended.Size)
            return {};
        auto& target = output->second;
        Pass result;
        result.owner = renderer;
        result.destination = ended;
        result.destination.Depth = {};
        result.Commands = renderer->frame->Commands;
        result.Device = renderer->device;
        result.PhysicalDevice = renderer->physicalDevice;
        result.Slot = static_cast<std::uint32_t>(renderer->frame - renderer->slots.data());
        result.SlotCount = VulkanRenderer::FramesInFlight;
        result.GetDeviceProcAddr = renderer->vulkan->vkGetDeviceProcAddr;
        result.ColourFormat = renderer->VulkanFormat(target.Description.PixelFormat);
        result.Samples = static_cast<VkSampleCountFlagBits>(target.Description.Samples);
        if (ended.Depth)
        {
            const auto zeta = renderer->targets.find(ended.Depth.Value);
            if (zeta == renderer->targets.end() || zeta->second.Description.Size != ended.Size)
                return {};
            auto& depth = zeta->second;
            renderer->Transition(depth, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            result.Depth = { depth.Image, depth.SampleView, renderer->VulkanFormat(depth.Description.PixelFormat) };
            if (depth.Description.Samples > 1 && (renderer->sampledDepthCounts & depth.Description.Samples) && renderer->capabilities.SampleShading)
            {
                auto& samples = depth.Raster;
                VkImageAspectFlags aspects = VK_IMAGE_ASPECT_DEPTH_BIT;
                if (depth.Description.PixelFormat == Format::Depth24Stencil8)
                    aspects |= VK_IMAGE_ASPECT_STENCIL_BIT;
                renderer->Transition(result.Commands, samples.Image, { aspects, 0, 1, 0, 1 }, samples.Layout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                samples.Layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                result.DepthSamples = { samples.Image, samples.SampleView, result.Depth.Format };
            }
        }
        if (ended.Material)
        {
            const auto found = renderer->targets.find(ended.Material.Value);
            if (found != renderer->targets.end() && found->second.Description.Size == ended.Size)
            {
                auto& material = found->second;
                renderer->Transition(material, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                result.Material = { material.Image, material.SampleView, renderer->VulkanFormat(material.Description.PixelFormat) };
            }
        }
        if (readColour)
        {
            const auto* copy = renderer->CopyOf(target);
            if (!copy)
                return {};
            result.Colour = { copy->Image, copy->SampleView, result.ColourFormat };
        }
        return result;
    }

    VkImageView Pass::ReadStencil(TargetHandle source) const
    {
        auto& renderer = static_cast<VulkanRenderer&>(*owner);
        const auto found = renderer.targets.find(source.Value);
        if (found == renderer.targets.end())
            return VK_NULL_HANDLE;
        auto& target = found->second;
        if (!Depth.Image || target.Image != Depth.Image || target.Description.PixelFormat != Format::Depth24Stencil8)
            return VK_NULL_HANDLE;
        if (!target.StencilView)
        {
            const VkImageViewCreateInfo info{ .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = Depth.Image, .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = Depth.Format, .subresourceRange = { VK_IMAGE_ASPECT_STENCIL_BIT, 0, 1, 0, 1 } };
            if (renderer.vulkan->vkCreateImageView(Device, &info, nullptr, &target.StencilView) != VK_SUCCESS)
                target.StencilView = VK_NULL_HANDLE;
        }
        return target.StencilView;
    }

    std::optional<Pass> Pass::Inspect(Backend& backend, const PresentInfo& frame)
    {
        auto pass = Open(backend, { .Frame = frame.Frame, .Color = frame.Source, .Size = frame.Size });
        if (!pass)
            return {};
        pass->destination.Color = {};
        pass->Colour = pass->Read(frame.Source);
        if (!pass->Colour.View)
            return {};
        return pass;
    }

    VkImageView Pass::ReadGammaRamp(const PresentInfo& frame) const noexcept
    {
        auto& renderer = static_cast<VulkanRenderer&>(*owner);
        if (!frame.GammaRamp || renderer.lost || renderer.pass)
            return VK_NULL_HANDLE;
        const auto ramp = renderer.textures.find(frame.GammaRamp.Value);
        if (ramp == renderer.textures.end())
            return VK_NULL_HANDLE;
        ramp->second.SampledFrame = renderer.GetFrameIndex();
        return ramp->second.View;
    }

    Input Pass::Read(TargetHandle source) const
    {
        auto& renderer = static_cast<VulkanRenderer&>(*owner);
        const auto input = renderer.targets.find(source.Value);
        if (input == renderer.targets.end() || source.Value == destination.Color.Value || renderer.lost || renderer.pass)
            return {};
        auto& target = input->second;
        renderer.Transition(target, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        return { target.Image, target.SampleView, renderer.VulkanFormat(target.Description.PixelFormat) };
    }

    void Pass::Draw(VkPipeline pipeline, VkPipelineLayout layout, VkDescriptorSet descriptors) const
    {
        auto& renderer = static_cast<VulkanRenderer&>(*owner);
        if (!destination.Color || !pipeline || !layout || !descriptors || renderer.lost || !renderer.frame || renderer.pass)
            return;
        const auto& vk = *renderer.vulkan;
        const auto size = destination.Size;
        const VkViewport viewport{ 0, 0, static_cast<float>(size.Width), static_cast<float>(size.Height), 0, 1 };
        const VkRect2D scissor{ {}, { size.Width, size.Height } };
        // The observer's pipeline has the colour attachment alone.
        auto colour = destination;
        colour.Material = {};
        renderer.BeginPass(colour);
        vk.vkCmdBindPipeline(Commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        vk.vkCmdBindDescriptorSets(Commands, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &descriptors, 0, nullptr);
        vk.vkCmdSetViewport(Commands, 0, 1, &viewport);
        vk.vkCmdSetScissor(Commands, 0, 1, &scissor);
        vk.vkCmdDraw(Commands, 3, 1, 0, 0);
        renderer.EndPass(colour);
        renderer.boundPipeline = VK_NULL_HANDLE;
        renderer.boundTextureSet = VK_NULL_HANDLE;
        renderer.boundUniformSet = VK_NULL_HANDLE;
        renderer.pushed.reset();
    }
}
