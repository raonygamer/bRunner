#include "render/vulkan/VulkanRenderer.hpp"

#include "Log.hpp"

#include <algorithm>
#include <cstring>

// The Vulkan backend's draws: descriptor sets and the commands of a draw.
namespace runner::render
{
    namespace
    {
        VkCompareOp vulkanCompare(CompareOperation operation)
        {
            // The enumerations share their order.
            return static_cast<VkCompareOp>(operation);
        }

        VkStencilOp vulkanStencil(StencilOperation operation)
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

        VkCullModeFlags vulkanCull(CullMode mode)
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

    VkDescriptorSet VulkanRenderer::allocateSet(VkDescriptorSetLayout layout)
    {
        FrameSlot& slot = *m_Frame;
        const VulkanLoader& vk = *m_Vulkan;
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
                if (const VkResult result = vk.vkCreateDescriptorPool(m_Device, &info, nullptr, &pool); result != VK_SUCCESS)
                {
                    fail("vkCreateDescriptorPool", result);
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
            if (vk.vkAllocateDescriptorSets(m_Device, &allocate, &set) != VK_SUCCESS)
            {
                // The pool is full: move to the next one.
                set = VK_NULL_HANDLE;
                slot.DescriptorPoolIndex++;
            }
        }
        return set;
    }

    VkDescriptorSet VulkanRenderer::descriptorSet(const DescriptorKey& key)
    {
        FrameSlot& slot = *m_Frame;
        if (const auto it = slot.DescriptorSets.find(key); it != slot.DescriptorSets.end())
        {
            return it->second;
        }
        const VkDescriptorSet set = allocateSet(m_SetLayout);
        if (!set)
        {
            return VK_NULL_HANDLE;
        }
        DescriptorWrites writes;
        describe(key, set, writes);
        m_Vulkan->vkUpdateDescriptorSets(m_Device, 1, &writes.Write, 0, nullptr);
        slot.DescriptorSets.emplace(key, set);
        return set;
    }

    VkDescriptorSet VulkanRenderer::uniformSet(const UniformKey& key)
    {
        // Draws in a row mostly stream into the same buffers with the same sizes.
        if (m_LastUniformSet && key == m_LastUniformKey)
        {
            return m_LastUniformSet;
        }
        FrameSlot& slot = *m_Frame;
        VkDescriptorSet set = VK_NULL_HANDLE;
        if (const auto it = slot.UniformSets.find(key); it != slot.UniformSets.end())
        {
            set = it->second;
        }
        else
        {
            set = allocateSet(m_UniformSetLayout);
            if (!set)
            {
                return VK_NULL_HANDLE;
            }
            const std::array<VkDescriptorBufferInfo, 2> buffers{ {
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
                    .pBufferInfo = &buffers[0],
                },
                {
                    .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                    .dstSet = set,
                    .dstBinding = binding::FragmentUniforms,
                    .descriptorCount = 1,
                    .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
                    .pBufferInfo = &buffers[1],
                },
            } };
            m_Vulkan->vkUpdateDescriptorSets(m_Device, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);
            slot.UniformSets.emplace(key, set);
        }
        m_LastUniformKey = key;
        m_LastUniformSet = set;
        return set;
    }

    void VulkanRenderer::pushDescriptors(const DescriptorKey& key)
    {
        if (m_Pushed == key)
        {
            return;
        }
        DescriptorWrites writes;
        describe(key, VK_NULL_HANDLE, writes);
        m_Vulkan->vkCmdPushDescriptorSetKHR(m_Frame->Commands, VK_PIPELINE_BIND_POINT_GRAPHICS, m_PipelineLayout, binding::TextureSet, 1, &writes.Write);
        m_Pushed = key;
    }

    void VulkanRenderer::describe(const DescriptorKey& key, VkDescriptorSet set, DescriptorWrites& writes) const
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

    void VulkanRenderer::draw(const PassInfo& pass, const DrawCall& call)
    {
        if (m_Lost || !m_Frame || !m_Rendering || call.State.Viewport.Width == 0 || call.State.Viewport.Height == 0)
        {
            return;
        }
        const VulkanLoader& vk = *m_Vulkan;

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
                if (const auto it = m_Textures.find(slot.Texture.Value); it != m_Textures.end() && it->second.Description.Type == slot.Type)
                {
                    view = it->second.View;
                    it->second.SampledFrame = frameIndex();
                }
            }
            else if (slot.Target && slot.Type == TextureType::Texture2D)
            {
                if (const auto it = m_Targets.find(slot.Target.Value); it != m_Targets.end())
                {
                    Target* read = &it->second;
                    if (slot.Target == pass.Color || slot.Target == pass.Depth)
                    {
                        if (copiedAttachment != slot.Target)
                        {
                            attachmentCopy = copyOf(it->second);
                            copiedAttachment = slot.Target;
                            barriers = true;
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
                view = m_Textures.at(m_EmptyTextures[static_cast<std::size_t>(slot.Type)].Value).View;
            }
            key.Views[i] = view;
            key.Samplers[i] = sampler(slot.Sampler);
        }
        if (barriers)
        {
            suspendRendering();
            for (Target* target : readTargets)
            {
                if (target && target->Layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
                {
                    transition(*target, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                }
            }
            resumeRendering();
        }

        // The draw's pipeline, or while it is being built, its fallback's.
        const bool fallbackGiven = m_Pipelines->libraries() && call.Fallback.VertexShader && call.Fallback.FragmentShader;
        VkPipeline drawPipeline = fallbackGiven && m_FallbackAlways ? VK_NULL_HANDLE : m_Pipelines->pipeline(call.Pipeline, !fallbackGiven);
        const bool fallback = !drawPipeline && fallbackGiven;
        if (fallback)
        {
            drawPipeline = m_Pipelines->linked(call.Fallback);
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
                if (const auto it = m_Buffers.find(range.Buffer.Value); it != m_Buffers.end() && range.Offset < it->second.Size)
                {
                    it->second.ReadFrame = frameIndex();
                    vertexBuffers[i] = it->second.Handle;
                    vertexOffsets[i] = range.Offset;
                    continue;
                }
            }
            const std::span<const std::byte> vertices = call.Vertices[i];
            // A binding without data reads zeros.
            const VkDeviceSize size = vertices.empty() ? 16 : vertices.size();
            const StreamAllocation allocation = stream(size, 16);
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
            indices = stream(call.Indices.size(), 4);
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
            const StreamAllocation allocation = stream(size, m_UniformAlignment);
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
        if (!streamUniforms(call.VertexUniforms, vertexExtra, m_VertexUniforms) || !streamUniforms(call.FragmentUniforms, fragmentExtra, m_FragmentUniforms))
        {
            return;
        }
        const UniformKey uniformKey{
            .VertexUniforms = m_VertexUniforms.Buffer,
            .FragmentUniforms = m_FragmentUniforms.Buffer,
            .VertexRange = m_VertexUniforms.Size,
            .FragmentRange = m_FragmentUniforms.Size,
        };
        const std::array<std::uint32_t, 2> uniformOffsets{ static_cast<std::uint32_t>(m_VertexUniforms.Offset), static_cast<std::uint32_t>(m_FragmentUniforms.Offset) };
        const VkDescriptorSet uniforms = uniformSet(uniformKey);
        VkDescriptorSet textures = VK_NULL_HANDLE;
        if (!uniforms || (!m_PushDescriptors && !(textures = descriptorSet(key))))
        {
            return;
        }

        const VkCommandBuffer commands = m_Frame->Commands;
        if (drawPipeline != m_BoundPipeline)
        {
            vk.vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, drawPipeline);
            m_BoundPipeline = drawPipeline;
        }
        if (m_PushDescriptors)
        {
            pushDescriptors(key);
        }
        else if (textures != m_BoundTextureSet)
        {
            vk.vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, m_PipelineLayout, binding::TextureSet, 1, &textures, 0, nullptr);
            m_BoundTextureSet = textures;
        }
        // Again where the uniforms' offsets moved: draws that reuse their uniforms keep them.
        if (uniforms != m_BoundUniformSet || uniformOffsets != m_BoundUniformOffsets)
        {
            vk.vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, m_PipelineLayout, binding::UniformSet, 1, &uniforms, static_cast<std::uint32_t>(uniformOffsets.size()), uniformOffsets.data());
            m_BoundUniformSet = uniforms;
            m_BoundUniformOffsets = uniformOffsets;
        }
        if (description.BindingCount)
        {
            vk.vkCmdBindVertexBuffers(commands, 0, description.BindingCount, vertexBuffers.data(), vertexOffsets.data());
        }

        const DrawState& state = call.State;
        const VkViewport viewport{
            .x = static_cast<float>(state.Viewport.X),
            .y = static_cast<float>(state.Viewport.Y),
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
        vk.vkCmdSetCullMode(commands, vulkanCull(state.Cull));
        vk.vkCmdSetFrontFace(commands, state.Front == FrontFace::Clockwise ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE);
        vk.vkCmdSetDepthTestEnable(commands, state.DepthTest ? VK_TRUE : VK_FALSE);
        vk.vkCmdSetDepthWriteEnable(commands, state.DepthWrite ? VK_TRUE : VK_FALSE);
        vk.vkCmdSetDepthCompareOp(commands, vulkanCompare(state.DepthCompare));
        vk.vkCmdSetDepthBiasEnable(commands, state.DepthBias ? VK_TRUE : VK_FALSE);
        vk.vkCmdSetDepthBias(commands, state.DepthBiasConstant, 0.0f, state.DepthBiasSlope);
        const StencilState& stencil = state.Stencil;
        vk.vkCmdSetStencilTestEnable(commands, stencil.Enable ? VK_TRUE : VK_FALSE);
        vk.vkCmdSetStencilOp(commands, VK_STENCIL_FACE_FRONT_AND_BACK, vulkanStencil(stencil.Fail), vulkanStencil(stencil.Pass), vulkanStencil(stencil.DepthFail), vulkanCompare(stencil.Compare));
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
