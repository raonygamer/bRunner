#include "render/vulkan/VulkanRenderer.hpp"

#include <runner/Log.hpp>

#include <algorithm>
#include <cstring>

/// @file
/// Vulkan descriptor management and per-draw command recording.
namespace runner::render
{
    namespace
    {
        /// Maps a depth or stencil comparison using the shared enumeration order.
        ///
        /// @param operation Comparison from a draw's dynamic state.
        /// @return Equivalent Vulkan compare operation.
        VkCompareOp VulkanCompare(CompareOperation operation)
        {
            // The enumerations share their order.
            return static_cast<VkCompareOp>(operation);
        }

        /// Converts a stencil update rule to Vulkan.
        ///
        /// @param operation Update selected by the stencil and depth tests.
        /// @return Matching stencil operation, preserving the sample for unknown rules.
        VkStencilOp VulkanStencil(StencilOperation operation)
        {
            switch (operation)
            {
            case StencilOperation::Keep:
                return VK_STENCIL_OP_KEEP;
            case StencilOperation::Zero:
                return VK_STENCIL_OP_ZERO;
            case StencilOperation::Replace:
                return VK_STENCIL_OP_REPLACE;
            case StencilOperation::IncrementClamp:
                return VK_STENCIL_OP_INCREMENT_AND_CLAMP;
            case StencilOperation::DecrementClamp:
                return VK_STENCIL_OP_DECREMENT_AND_CLAMP;
            case StencilOperation::Invert:
                return VK_STENCIL_OP_INVERT;
            case StencilOperation::IncrementWrap:
                return VK_STENCIL_OP_INCREMENT_AND_WRAP;
            case StencilOperation::DecrementWrap:
                return VK_STENCIL_OP_DECREMENT_AND_WRAP;
            }
            return VK_STENCIL_OP_KEEP;
        }

        /// Selects which polygon faces the rasterizer discards.
        ///
        /// @param mode Faces culled by the portable draw state.
        /// @return Vulkan face mask, zero for no culling or an unknown mode.
        VkCullModeFlags VulkanCull(CullMode mode)
        {
            switch (mode)
            {
            case CullMode::None:
                return VK_CULL_MODE_NONE;
            case CullMode::Front:
                return VK_CULL_MODE_FRONT_BIT;
            case CullMode::Back:
                return VK_CULL_MODE_BACK_BIT;
            case CullMode::FrontAndBack:
                return VK_CULL_MODE_FRONT_AND_BACK;
            }
            return VK_CULL_MODE_NONE;
        }

        static_assert(VK_COMPARE_OP_NEVER == static_cast<int>(CompareOperation::Never) && VK_COMPARE_OP_ALWAYS == static_cast<int>(CompareOperation::Always) && VK_COMPARE_OP_GREATER_OR_EQUAL == static_cast<int>(CompareOperation::GreaterEqual));
    }

    VkDescriptorSet VulkanRenderer::AllocateSet(VkDescriptorSetLayout layout)
    {
        FrameSlot& slot = *frame;
        const VulkanLoader& vk = *vulkan;
        VkDescriptorSet set = VK_NULL_HANDLE;
        while (!set)
        {
            if (slot.DescriptorPoolIndex == slot.DescriptorPools.size())
            {
                const std::array<VkDescriptorPoolSize, 2> sizes{ {
                    { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 2 * 1024 },
                    { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, binding::TextureSlots * 1024 },
                } };
                const VkDescriptorPoolCreateInfo info{
                    .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
                    .maxSets = 2 * 1024,
                    .poolSizeCount = static_cast<std::uint32_t>(sizes.size()),
                    .pPoolSizes = sizes.data(),
                };
                VkDescriptorPool pool = VK_NULL_HANDLE;
                if (const VkResult result = vk.vkCreateDescriptorPool(device, &info, nullptr, &pool); result != VK_SUCCESS)
                {
                    Fail("vkCreateDescriptorPool", result);
                    return VK_NULL_HANDLE;
                }
                slot.DescriptorPools.push_back(pool);
            }
            const VkDescriptorSetAllocateInfo allocate{
                .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
                .descriptorPool = slot.DescriptorPools[slot.DescriptorPoolIndex],
                .descriptorSetCount = 1,
                .pSetLayouts = &layout,
            };
            if (vk.vkAllocateDescriptorSets(device, &allocate, &set) != VK_SUCCESS)
            {
                // The pool is full: move to the next one.
                set = VK_NULL_HANDLE;
                slot.DescriptorPoolIndex++;
            }
        }
        return set;
    }

    VkDescriptorSet VulkanRenderer::DescriptorSet(const DescriptorKey& key)
    {
        FrameSlot& slot = *frame;
        if (const auto it = slot.DescriptorSets.find(key); it != slot.DescriptorSets.end())
        {
            return it->second;
        }
        const VkDescriptorSet set = AllocateSet(setLayout);
        if (!set)
        {
            return VK_NULL_HANDLE;
        }
        DescriptorWrites writes;
        Describe(key, set, writes);
        if (separateTextureWrites)
        {
            std::array<VkWriteDescriptorSet, binding::TextureSlots> bindingWrites{};
            for (std::uint32_t i = 0; i < bindingWrites.size(); ++i)
            {
                bindingWrites[i] = writes.Write;
                bindingWrites[i].dstBinding += i;
                bindingWrites[i].descriptorCount = 1;
                bindingWrites[i].pImageInfo = &writes.Images[i];
            }
            vulkan->vkUpdateDescriptorSets(device, static_cast<std::uint32_t>(bindingWrites.size()), bindingWrites.data(), 0, nullptr);
        }
        else
        {
            vulkan->vkUpdateDescriptorSets(device, 1, &writes.Write, 0, nullptr);
        }
        slot.DescriptorSets.emplace(key, set);
        return set;
    }

    VkDescriptorSet VulkanRenderer::UniformSet(const UniformKey& key)
    {
        // Draws in a row mostly stream into the same buffers with the same sizes.
        if (lastUniformSet && key == lastUniformKey)
        {
            return lastUniformSet;
        }
        FrameSlot& slot = *frame;
        VkDescriptorSet set = VK_NULL_HANDLE;
        if (const auto it = slot.UniformSets.find(key); it != slot.UniformSets.end())
        {
            set = it->second;
        }
        else
        {
            set = AllocateSet(uniformSetLayout);
            if (!set)
            {
                return VK_NULL_HANDLE;
            }
            const std::array<VkDescriptorBufferInfo, 2> bufferInfos{ {
                { key.VertexUniforms, 0, key.VertexRange },
                { key.FragmentUniforms, 0, key.FragmentRange },
            } };
            const std::array<VkWriteDescriptorSet, 2> writes{ {
                {
                    .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                    .dstSet = set,
                    .dstBinding = binding::VertexUniforms,
                    .descriptorCount = 1,
                    .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
                    .pBufferInfo = &bufferInfos[0],
                },
                {
                    .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                    .dstSet = set,
                    .dstBinding = binding::FragmentUniforms,
                    .descriptorCount = 1,
                    .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
                    .pBufferInfo = &bufferInfos[1],
                },
            } };
            vulkan->vkUpdateDescriptorSets(device, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);
            slot.UniformSets.emplace(key, set);
        }
        lastUniformKey = key;
        lastUniformSet = set;
        return set;
    }

    void VulkanRenderer::PushDescriptors(const DescriptorKey& key)
    {
        if (pushed == key)
        {
            return;
        }
        DescriptorWrites writes;
        Describe(key, VK_NULL_HANDLE, writes);
        vulkan->vkCmdPushDescriptorSetKHR(frame->Commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout, binding::TextureSet, 1, &writes.Write);
        pushed = key;
    }

    void VulkanRenderer::Describe(const DescriptorKey& key, VkDescriptorSet set, DescriptorWrites& writes) const
    {
        for (std::uint32_t i = 0; i < binding::TextureSlots; i++)
        {
            writes.Images[i] = { key.Samplers[i], key.Views[i], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
        }
        // The texture bindings are consecutive, written as one array.
        writes.Write = {
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = set,
            .dstBinding = binding::FirstTexture,
            .descriptorCount = binding::TextureSlots,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .pImageInfo = writes.Images.data(),
        };
    }

    void VulkanRenderer::Draw(const PassInfo& drawPass, const DrawCall& call)
    {
        if (lost || !frame || !rendering || call.State.Viewport.Width == 0 || call.State.Viewport.Height == 0)
        {
            return;
        }
        const VulkanLoader& vk = *vulkan;

        // Textures, and targets earlier passes drew, which must leave their attachment
        // layout outside the pass's rendering before they are read.
        DescriptorKey key;
        std::array<Target*, binding::TextureSlots> readTargets{};
        bool barriers = false;
        // The NV2A reads the surface a draw writes as it was before the draw; an attachment
        // cannot be sampled, so such draws read a copy, made once for all their stages.
        Target* attachmentCopy = nullptr;
        TargetHandle copiedAttachment;
        for (std::uint32_t i = 0; i < binding::TextureSlots; i++)
        {
            const TextureBinding& slot = call.Textures[i];
            VkImageView view = VK_NULL_HANDLE;
            if (slot.Texture)
            {
                if (const auto it = textures.find(slot.Texture.Value); it != textures.end() && it->second.Description.Type == slot.Type)
                {
                    view = it->second.View;
                    it->second.SampledFrame = GetFrameIndex();
                }
            }
            else if (slot.Target && slot.Type == TextureType::Texture2D)
            {
                if (const auto it = targets.find(slot.Target.Value); it != targets.end())
                {
                    Target* read = &it->second;
                    if (slot.Target == drawPass.Color || slot.Target == drawPass.Depth)
                    {
                        if (copiedAttachment != slot.Target)
                        {
                            auto& source = it->second;
                            if (slot.Snapshot && source.Group == slot.Snapshot && source.CopyFrame == drawPass.Frame && source.CopyPass == drawPass.Index)
                                attachmentCopy = &targets.at(source.Copy.Value);
                            else
                            {
                                attachmentCopy = CopyOf(source);
                                if (attachmentCopy)
                                {
                                    source.CopyFrame = drawPass.Frame;
                                    source.CopyPass = drawPass.Index;
                                    source.Group = slot.Snapshot;
                                }
                                barriers = true;
                            }
                            copiedAttachment = slot.Target;
                        }
                        read = attachmentCopy;
                    }
                    if (read)
                    {
                        view = read->SampleView;
                        readTargets[i] = read;
                        barriers |= read->Layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                    }
                }
            }
            if (!view)
            {
                view = textures.at(emptyTextures[static_cast<std::size_t>(slot.Type)].Value).View;
            }
            key.Views[i] = view;
            key.Samplers[i] = Sampler(slot.Sampler);
        }
        if (barriers)
        {
            SuspendRendering();
            for (Target* target : readTargets)
            {
                if (target && target->Layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
                {
                    Transition(*target, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                }
            }
            ResumeRendering();
        }

        // The draw's pipeline, or while it is being built, its fallback's.
        const bool fallbackGiven = pipelines->HasLibraries() && call.Fallback.VertexShader && call.Fallback.FragmentShader;
        const auto select = [this, fallbackGiven](const PipelineDescription& description, bool link)
        {
            const auto pipeline = [this, fallbackGiven, link](const PipelineDescription& pipelineKey)
            {
                return link ? pipelines->Linked(pipelineKey) : pipelines->Pipeline(pipelineKey, !fallbackGiven);
            };
            // An observer may request the preferred format even when the user selected eight bits.
            if (description.Samples == rasterSamples && description.ColorFormat == attachmentFormat && description.MaterialFormat == materialFormat)
                return pipeline(description);
            auto pipelineKey = description;
            pipelineKey.Samples = rasterSamples;
            pipelineKey.ColorFormat = attachmentFormat;
            pipelineKey.MaterialFormat = materialFormat;
            return pipeline(pipelineKey);
        };
        VkPipeline drawPipeline = fallbackGiven && fallbackAlways ? VK_NULL_HANDLE : select(call.Pipeline, false);
        const bool fallback = !drawPipeline && fallbackGiven;
        if (fallback)
        {
            drawPipeline = select(call.Fallback, true);
        }
        if (!drawPipeline)
        {
            return;
        }
        const PipelineDescription& description = fallback ? call.Fallback : call.Pipeline;

        // The draw's data, streamed into this frame's buffers.
        std::array<VkBuffer, binding::MaxVertexAttributes> vertexBuffers{};
        std::array<VkDeviceSize, binding::MaxVertexAttributes> vertexOffsets{};
        for (std::uint32_t i = 0; i < description.BindingCount; i++)
        {
            if (const VertexBufferRange& range = call.VertexBuffers[i]; range.Buffer)
            {
                if (const auto it = buffers.find(range.Buffer.Value); it != buffers.end() && range.Offset < it->second.Size)
                {
                    it->second.ReadFrame = GetFrameIndex();
                    vertexBuffers[i] = it->second.Handle;
                    vertexOffsets[i] = range.Offset;
                    continue;
                }
            }
            const std::span<const std::byte> vertices = call.Vertices[i];
            // A binding without data reads zeros.
            const VkDeviceSize size = vertices.empty() ? 16 : vertices.size();
            const StreamAllocation allocation = Stream(size, 16);
            if (!allocation.Buffer)
            {
                return;
            }
            if (vertices.empty())
            {
                std::memset(allocation.Pointer, 0, 16);
            }
            else
            {
                std::memcpy(allocation.Pointer, vertices.data(), vertices.size());
            }
            vertexBuffers[i] = allocation.Buffer;
            vertexOffsets[i] = allocation.Offset;
        }
        StreamAllocation indices;
        if (!call.Indices.empty())
        {
            indices = Stream(call.Indices.size(), 4);
            if (!indices.Buffer)
            {
                return;
            }
            std::memcpy(indices.Pointer, call.Indices.data(), call.Indices.size());
        }
        // A fallback's shaders read their data after the draw's uniforms.
        const auto streamUniforms = [&](const UniformData& data, std::span<const std::byte> extra, StreamedUniforms& last) -> bool
        {
            const VkDeviceSize size = std::max<VkDeviceSize>(data.Bytes.size() + extra.size(), 16);
            const std::uint64_t version = extra.empty() ? data.Version : 0;
            if (version != 0 && version == last.Version && size == last.Size && last.Buffer)
            {
                return true;
            }
            const StreamAllocation allocation = Stream(size, uniformAlignment);
            if (!allocation.Buffer)
            {
                return false;
            }
            // Each byte once: the data, then zeros for the rest of the block's size. The
            // memory is written straight to the device, so writing it twice costs twice.
            std::memcpy(allocation.Pointer, data.Bytes.data(), data.Bytes.size());
            if (!extra.empty())
            {
                std::memcpy(allocation.Pointer + data.Bytes.size(), extra.data(), extra.size());
            }
            if (const VkDeviceSize written = data.Bytes.size() + extra.size(); written < size)
            {
                std::memset(allocation.Pointer + written, 0, size - written);
            }
            last = { version, allocation.Buffer, allocation.Offset, size };
            return true;
        };
        const std::span<const std::byte> vertexExtra = fallback ? call.FallbackVertexData : std::span<const std::byte>();
        const std::span<const std::byte> fragmentExtra = fallback ? call.FallbackFragmentData : std::span<const std::byte>();
        if (!streamUniforms(call.VertexUniforms, vertexExtra, vertexUniforms) || !streamUniforms(call.FragmentUniforms, fragmentExtra, fragmentUniforms))
        {
            return;
        }
        const UniformKey uniformKey{
            .VertexUniforms = vertexUniforms.Buffer,
            .FragmentUniforms = fragmentUniforms.Buffer,
            .VertexRange = vertexUniforms.Size,
            .FragmentRange = fragmentUniforms.Size,
        };
        const std::array<std::uint32_t, 2> uniformOffsets{ static_cast<std::uint32_t>(vertexUniforms.Offset), static_cast<std::uint32_t>(fragmentUniforms.Offset) };
        const VkDescriptorSet uniforms = UniformSet(uniformKey);
        VkDescriptorSet textureSet = VK_NULL_HANDLE;
        if (!uniforms || (!pushDescriptors && !(textureSet = DescriptorSet(key))))
        {
            return;
        }

        const VkCommandBuffer commands = frame->Commands;
        if (drawPipeline != boundPipeline)
        {
            vk.vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, drawPipeline);
            boundPipeline = drawPipeline;
        }
        if (pushDescriptors)
        {
            PushDescriptors(key);
        }
        else if (textureSet != boundTextureSet)
        {
            vk.vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout, binding::TextureSet, 1, &textureSet, 0, nullptr);
            boundTextureSet = textureSet;
        }
        // Again where the uniforms' offsets moved: draws that reuse their uniforms keep them.
        if (uniforms != boundUniformSet || uniformOffsets != boundUniformOffsets)
        {
            vk.vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout, binding::UniformSet, 1, &uniforms, static_cast<std::uint32_t>(uniformOffsets.size()), uniformOffsets.data());
            boundUniformSet = uniforms;
            boundUniformOffsets = uniformOffsets;
        }
        if (description.BindingCount)
        {
            vk.vkCmdBindVertexBuffers(commands, 0, description.BindingCount, vertexBuffers.data(), vertexOffsets.data());
        }

        const DrawState& state = call.State;
        const VkViewport viewport{
            .x = static_cast<float>(state.Viewport.X) + state.OffsetX,
            .y = static_cast<float>(state.Viewport.Y) + state.OffsetY,
            .width = static_cast<float>(state.Viewport.Width),
            .height = static_cast<float>(state.Viewport.Height),
            .minDepth = 0.0f,
            .maxDepth = 1.0f,
        };
        vk.vkCmdSetViewport(commands, 0, 1, &viewport);
        // Scissors cannot start left of or above the target.
        const std::int64_t left = std::max<std::int64_t>(state.Scissor.X, 0);
        const std::int64_t top = std::max<std::int64_t>(state.Scissor.Y, 0);
        const std::int64_t right = std::max<std::int64_t>(std::int64_t(state.Scissor.X) + state.Scissor.Width, left);
        const std::int64_t bottom = std::max<std::int64_t>(std::int64_t(state.Scissor.Y) + state.Scissor.Height, top);
        const VkRect2D scissor{
            { static_cast<std::int32_t>(left), static_cast<std::int32_t>(top) },
            { static_cast<std::uint32_t>(right - left), static_cast<std::uint32_t>(bottom - top) },
        };
        vk.vkCmdSetScissor(commands, 0, 1, &scissor);
        vk.vkCmdSetCullMode(commands, VulkanCull(state.Cull));
        vk.vkCmdSetFrontFace(commands, state.Front == FrontFace::Clockwise ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE);
        vk.vkCmdSetDepthTestEnable(commands, state.DepthTest ? VK_TRUE : VK_FALSE);
        vk.vkCmdSetDepthWriteEnable(commands, state.DepthWrite ? VK_TRUE : VK_FALSE);
        vk.vkCmdSetDepthCompareOp(commands, VulkanCompare(state.DepthCompare));
        vk.vkCmdSetDepthBiasEnable(commands, state.DepthBias ? VK_TRUE : VK_FALSE);
        vk.vkCmdSetDepthBias(commands, state.DepthBiasConstant, 0.0f, state.DepthBiasSlope);
        const StencilState& stencil = state.Stencil;
        vk.vkCmdSetStencilTestEnable(commands, stencil.Enable ? VK_TRUE : VK_FALSE);
        vk.vkCmdSetStencilOp(commands, VK_STENCIL_FACE_FRONT_AND_BACK, VulkanStencil(stencil.Fail), VulkanStencil(stencil.Pass), VulkanStencil(stencil.DepthFail), VulkanCompare(stencil.Compare));
        vk.vkCmdSetStencilCompareMask(commands, VK_STENCIL_FACE_FRONT_AND_BACK, stencil.CompareMask);
        vk.vkCmdSetStencilWriteMask(commands, VK_STENCIL_FACE_FRONT_AND_BACK, stencil.WriteMask);
        vk.vkCmdSetStencilReference(commands, VK_STENCIL_FACE_FRONT_AND_BACK, stencil.Reference);
        vk.vkCmdSetBlendConstants(commands, state.BlendConstant.data());

        if (indices.Buffer)
        {
            vk.vkCmdBindIndexBuffer(commands, indices.Buffer, indices.Offset, call.WideIndices ? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16);
            vk.vkCmdDrawIndexed(commands, call.Count, 1, 0, 0, 0);
        }
        else
        {
            vk.vkCmdDraw(commands, call.Count, 1, 0, 0);
        }
    }
}
