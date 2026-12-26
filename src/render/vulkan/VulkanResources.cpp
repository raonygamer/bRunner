#include "render/vulkan/VulkanRenderer.hpp"

#include <runner/Log.hpp>
#include <runner/platform/Paths.hpp>

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <system_error>

/// @file
/// Vulkan shaders, textures, samplers, streaming buffers, descriptor and pipeline layouts, and pipeline cache
/// setup.
namespace runner::render
{
    namespace
    {
        /// Allocation granularity in bytes for per-frame streaming buffers.
        ///
        /// Each slot reuses its blocks and adds larger multiples for individual requests that exceed one block.
        constexpr VkDeviceSize StreamBlockSize = VkDeviceSize{ 8 } << 20;
        /// Nominal number of texture sets or uniform sets per descriptor pool.
        constexpr std::uint32_t SetsPerPool = 1024;

        /// Folds one field into a descriptor or sampler cache hash.
        ///
        /// @param hash Hash of the preceding fields.
        /// @param value Field bits to mix in.
        /// @return Updated hash including the next field.
        std::size_t Combine(std::size_t hash, std::uint64_t value) noexcept
        {
            return hash ^ (static_cast<std::size_t>(value) + 0x9E3779B97F4A7C15ull + (hash << 6) + (hash >> 2));
        }

        /// Normalizes non-dispatchable Vulkan handles for hashing across platforms.
        ///
        /// @tparam Handle Native handle type, either a pointer or an integer.
        /// @param handle Resource handle to hash.
        /// @return Integer containing the handle bits.
        template <typename Handle>
        std::uint64_t HandleBits(Handle handle) noexcept
        {
            // Non-dispatchable handles are pointers or 64-bit integers, depending on the
            // platform.
            if constexpr (std::is_pointer_v<Handle>)
            {
                return reinterpret_cast<std::uintptr_t>(handle);
            }
            else
            {
                return handle;
            }
        }

        /// Converts within-level texture filtering to a Vulkan sampler setting.
        ///
        /// @param filter Filter selected for magnification or minification.
        /// @return Nearest filtering for Filter::Nearest and linear filtering otherwise.
        VkFilter VulkanFilter(Filter filter)
        {
            return filter == Filter::Nearest ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
        }

        /// Converts one axis of sampler addressing.
        ///
        /// @param mode Coordinate wrapping or clamping rule.
        /// @return Corresponding Vulkan address mode, defaulting to repeat.
        VkSamplerAddressMode VulkanAddress(AddressMode mode)
        {
            switch (mode)
            {
            case AddressMode::Repeat:
                return VK_SAMPLER_ADDRESS_MODE_REPEAT;
            case AddressMode::MirroredRepeat:
                return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
            case AddressMode::ClampToEdge:
                return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            case AddressMode::ClampToBorder:
                return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
            }
            return VK_SAMPLER_ADDRESS_MODE_REPEAT;
        }

        /// Storage unit for texture row and slice calculations.
        struct BlockSize
        {
            std::uint32_t Texels; ///< Side length in texels of one square storage block.
            std::uint32_t Bytes;  ///< Encoded bytes in one block.
        };

        /// Determines the packing used to validate texture uploads.
        ///
        /// @param format Texture pixel format.
        /// @return Four by four blocks of 8 or 16 bytes for compressed textures, one four-byte texel otherwise.
        BlockSize GetBlockSize(Format format)
        {
            switch (format)
            {
            case Format::BC1:
                return { 4, 8 };
            case Format::BC2:
            case Format::BC7:
            case Format::BC3:
                return { 4, 16 };
            default:
                return { 1, 4 };
            }
        }

        /// Aligns a streaming offset or block size to the requested granularity.
        ///
        /// @param value Byte count with room for rounding up.
        /// @param alignment Nonzero byte multiple.
        /// @return Smallest multiple of @p alignment at least as large as @p value.
        VkDeviceSize AlignUp(VkDeviceSize value, VkDeviceSize alignment)
        {
            return (value + alignment - 1) / alignment * alignment;
        }
    }

    std::size_t VulkanRenderer::DescriptorKeyHash::operator()(const DescriptorKey& key) const noexcept
    {
        std::size_t hash = 0;
        for (std::uint32_t i = 0; i < binding::TextureSlots; i++)
        {
            hash = Combine(hash, HandleBits(key.Views[i]));
            hash = Combine(hash, HandleBits(key.Samplers[i]));
        }
        return hash;
    }

    std::size_t VulkanRenderer::UniformKeyHash::operator()(const UniformKey& key) const noexcept
    {
        std::size_t hash = Combine(0, HandleBits(key.VertexUniforms));
        hash = Combine(hash, HandleBits(key.FragmentUniforms));
        return Combine(hash, key.VertexRange << 32 | key.FragmentRange);
    }

    std::size_t VulkanRenderer::SamplerHash::operator()(const SamplerDescription& description) const noexcept
    {
        std::uint32_t bias = 0;
        std::memcpy(&bias, &description.LevelBias, sizeof(bias));
        const std::uint64_t packed = static_cast<std::uint64_t>(description.Minify) | static_cast<std::uint64_t>(description.Magnify) << 2 |
                                     static_cast<std::uint64_t>(description.Mipmap) << 4 | static_cast<std::uint64_t>(description.U) << 6 |
                                     static_cast<std::uint64_t>(description.V) << 9 | static_cast<std::uint64_t>(description.W) << 12 |
                                     static_cast<std::uint64_t>(description.WhiteBorder) << 15 | static_cast<std::uint64_t>(description.Anisotropy) << 16 | std::uint64_t{ bias } << 32;
        return Combine(0, packed);
    }

    bool VulkanRenderer::CreateDrawResources(std::string& failure)
    {
        const VulkanLoader& vk = *vulkan;
        // Textures are in one set, pushed where the device can; uniforms in another, whose
        // buffers draws share, each binding it with its uniforms' offsets as dynamic offsets.
        std::array<VkDescriptorSetLayoutBinding, binding::TextureSlots> textureBindings{};
        for (std::uint32_t i = 0; i < binding::TextureSlots; i++)
        {
            textureBindings[i] = {
                .binding = binding::FirstTexture + i,
                .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                .descriptorCount = 1,
                .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
            };
        }
        const VkDescriptorSetLayoutCreateInfo textureLayout{
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .flags = pushDescriptors ? VkDescriptorSetLayoutCreateFlags{ VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR } : 0,
            .bindingCount = static_cast<std::uint32_t>(textureBindings.size()),
            .pBindings = textureBindings.data(),
        };
        const std::array<VkDescriptorSetLayoutBinding, 2> uniforms{ {
            {
                .binding = binding::VertexUniforms,
                .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
                .descriptorCount = 1,
                .stageFlags = VK_SHADER_STAGE_VERTEX_BIT,
            },
            {
                .binding = binding::FragmentUniforms,
                .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
                .descriptorCount = 1,
                .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
            },
        } };
        const VkDescriptorSetLayoutCreateInfo uniformLayout{
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .bindingCount = static_cast<std::uint32_t>(uniforms.size()),
            .pBindings = uniforms.data(),
        };
        if (vk.vkCreateDescriptorSetLayout(device, &textureLayout, nullptr, &setLayout) != VK_SUCCESS ||
            vk.vkCreateDescriptorSetLayout(device, &uniformLayout, nullptr, &uniformSetLayout) != VK_SUCCESS)
        {
            failure = "creating the descriptor set layouts failed";
            return false;
        }
        static_assert(binding::TextureSet == 0 && binding::UniformSet == 1, "the pipeline layout lists the sets in this order");
        const std::array<VkDescriptorSetLayout, 2> setLayouts{ setLayout, uniformSetLayout };
        const VkPipelineLayoutCreateInfo pipelineLayoutInfo{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .setLayoutCount = static_cast<std::uint32_t>(setLayouts.size()),
            .pSetLayouts = setLayouts.data(),
        };
        if (vk.vkCreatePipelineLayout(device, &pipelineLayoutInfo, nullptr, &pipelineLayout) != VK_SUCCESS)
        {
            failure = "creating the pipeline layout failed";
            return false;
        }
        pipelines = std::make_unique<VulkanPipelines>(vk, VulkanPipelines::Settings{
                                                              .Device = device,
                                                              .Layout = pipelineLayout,
                                                              .ColorFormat = VulkanFormat(Format::BGRA8),
                                                              .Depth16Format = VulkanFormat(Format::Depth16),
                                                              .Depth24Stencil8Format = VulkanFormat(Format::Depth24Stencil8),
                                                              .SampleCounts = capabilities.SampleCounts,
                                                              .DepthClamp = capabilities.DepthClamp,
                                                              .Libraries = capabilities.FallbackShaders,
                                                              .Directory = platform::GetCacheDirectory(),
                                                          });

        // One transparent black texel of each type.
        const std::array<std::byte, 4> black{};
        for (const TextureType type : { TextureType::Texture2D, TextureType::Cube, TextureType::Volume })
        {
            const TextureHandle texture{ nextInternal++ };
            CreateTexture(texture, { .Type = type, .Size = { 1, 1 } });
            if (!textures.contains(texture.Value))
            {
                failure = "creating the empty textures failed";
                return false;
            }
            for (std::uint32_t face = 0; face < (type == TextureType::Cube ? 6u : 1u); face++)
            {
                UpdateTexture(texture, 0, face, black, 4);
            }
            emptyTextures[static_cast<std::size_t>(type)] = texture;
        }
        return true;
    }

    VkDeviceMemory VulkanRenderer::Allocate(const VkMemoryRequirements& requirements, VkMemoryPropertyFlags wanted, VkMemoryPropertyFlags fallback)
    {
        std::uint32_t type = MemoryType(requirements.memoryTypeBits, wanted);
        if (type == std::numeric_limits<std::uint32_t>::max())
        {
            type = MemoryType(requirements.memoryTypeBits, fallback);
        }
        if (type == std::numeric_limits<std::uint32_t>::max())
        {
            return VK_NULL_HANDLE;
        }
        const VkMemoryAllocateInfo info{
            .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
            .allocationSize = requirements.size,
            .memoryTypeIndex = type,
        };
        VkDeviceMemory memory = VK_NULL_HANDLE;
        if (const VkResult result = vulkan->vkAllocateMemory(device, &info, nullptr, &memory); result != VK_SUCCESS)
        {
            LogLine("vulkan: allocation of {} bytes failed: {}", requirements.size, static_cast<int>(result));
            return VK_NULL_HANDLE;
        }
        return memory;
    }

    VulkanRenderer::StreamAllocation VulkanRenderer::Stream(VkDeviceSize size, VkDeviceSize alignment)
    {
        FrameSlot& slot = *frame;
        while (slot.StreamBlockIndex < slot.Stream.size())
        {
            const StreamBlock& block = slot.Stream[slot.StreamBlockIndex];
            const VkDeviceSize offset = AlignUp(slot.StreamUsed, alignment);
            if (offset + size <= block.Size)
            {
                slot.StreamUsed = offset + size;
                return { block.Buffer, offset, block.Mapped + offset };
            }
            slot.StreamBlockIndex++;
            slot.StreamUsed = 0;
        }

        const VulkanLoader& vk = *vulkan;
        StreamBlock block{ .Size = std::max(StreamBlockSize, AlignUp(size, StreamBlockSize)) };
        const VkBufferCreateInfo info{
            .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
            .size = block.Size,
            .usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
            .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        };
        if (const VkResult result = vk.vkCreateBuffer(device, &info, nullptr, &block.Buffer); result != VK_SUCCESS)
        {
            Fail("vkCreateBuffer", result);
            return {};
        }
        VkMemoryRequirements requirements;
        vk.vkGetBufferMemoryRequirements(device, block.Buffer, &requirements);
        // Memory the GPU reads quickly and the CPU writes directly where the device has it,
        // or else host memory the GPU reads across the bus.
        constexpr VkMemoryPropertyFlags Host = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        block.Memory = Allocate(requirements, Host | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, Host);
        void* mapped = nullptr;
        if (!block.Memory || vk.vkBindBufferMemory(device, block.Buffer, block.Memory, 0) != VK_SUCCESS ||
            vk.vkMapMemory(device, block.Memory, 0, VK_WHOLE_SIZE, 0, &mapped) != VK_SUCCESS)
        {
            vk.vkDestroyBuffer(device, block.Buffer, nullptr);
            if (block.Memory)
            {
                vk.vkFreeMemory(device, block.Memory, nullptr);
            }
            Fail("streaming buffer allocation", VK_ERROR_OUT_OF_DEVICE_MEMORY);
            return {};
        }
        block.Mapped = static_cast<std::byte*>(mapped);
        slot.Stream.push_back(block);
        slot.StreamBlockIndex = slot.Stream.size() - 1;
        slot.StreamUsed = size;
        return { block.Buffer, 0, block.Mapped };
    }

    void VulkanRenderer::CreateShader(ShaderHandle handle, ShaderStage stage, std::span<const std::uint32_t> module)
    {
        if (lost || module.empty())
        {
            return;
        }
        const VkShaderModuleCreateInfo info{
            .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
            .codeSize = module.size_bytes(),
            .pCode = module.data(),
        };
        VkShaderModule shader = VK_NULL_HANDLE;
        if (const VkResult result = vulkan->vkCreateShaderModule(device, &info, nullptr, &shader); result != VK_SUCCESS)
        {
            LogLine("vulkan: vkCreateShaderModule failed: {}", static_cast<int>(result));
            return;
        }
        shaders.insert_or_assign(handle.Value, shader);
        pipelines->AddShader(handle, shader, module, stage);
    }

    void VulkanRenderer::PrepareFallback(ShaderHandle shader)
    {
        if (!lost)
        {
            pipelines->PrepareFallback(shader);
        }
    }

    void VulkanRenderer::DestroyShader(ShaderHandle handle)
    {
        const auto it = shaders.find(handle.Value);
        if (it == shaders.end())
        {
            return;
        }
        // Pipelines made from it go with it.
        std::vector<VkPipeline> removed = pipelines->RemoveShader(handle);
        if (std::ranges::find(removed, boundPipeline) != removed.end())
        {
            boundPipeline = VK_NULL_HANDLE;
        }
        Defer([this, module = it->second, removed = std::move(removed)]
        {
            for (const VkPipeline pipeline : removed)
            {
                vulkan->vkDestroyPipeline(device, pipeline, nullptr);
            }
            vulkan->vkDestroyShaderModule(device, module, nullptr);
        });
        shaders.erase(it);
    }

    void VulkanRenderer::CreateTexture(TextureHandle handle, const TextureDescription& description)
    {
        const VulkanLoader& vk = *vulkan;
        const VkFormat format = VulkanFormat(description.PixelFormat);
        if (format == VK_FORMAT_UNDEFINED || IsDepth(description.PixelFormat) || (IsBlockCompressed(description.PixelFormat) && !capabilities.BlockCompression) ||
            description.Size.Width == 0 || description.Size.Height == 0 || !EnsureFrame())
        {
            return;
        }
        const bool cube = description.Type == TextureType::Cube;
        const bool volume = description.Type == TextureType::Volume;
        const std::uint32_t layers = cube ? 6 : 1;
        const std::uint32_t levels = std::max(description.Levels, 1u);
        Texture texture{ .Description = description };
        texture.Description.Levels = levels;
        const VkImageCreateInfo image{
            .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
            .flags = cube ? static_cast<VkImageCreateFlags>(VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT) : 0u,
            .imageType = volume ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D,
            .format = format,
            .extent = { description.Size.Width, description.Size.Height, volume ? std::max(description.Depth, 1u) : 1u },
            .mipLevels = levels,
            .arrayLayers = layers,
            .samples = VK_SAMPLE_COUNT_1_BIT,
            .tiling = VK_IMAGE_TILING_OPTIMAL,
            .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
            .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
            .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        };
        if (const VkResult result = vk.vkCreateImage(device, &image, nullptr, &texture.Image); result != VK_SUCCESS)
        {
            LogLine("vulkan: vkCreateImage failed: {}, texture {}x{}", static_cast<int>(result), description.Size.Width, description.Size.Height);
            return;
        }
        VkMemoryRequirements requirements;
        vk.vkGetImageMemoryRequirements(device, texture.Image, &requirements);
        texture.Memory = Allocate(requirements, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0);
        if (!texture.Memory || vk.vkBindImageMemory(device, texture.Image, texture.Memory, 0) != VK_SUCCESS)
        {
            DestroyTextureResources(texture);
            return;
        }
        VkImageViewType viewType = VK_IMAGE_VIEW_TYPE_2D;
        if (cube)
        {
            viewType = VK_IMAGE_VIEW_TYPE_CUBE;
        }
        else if (volume)
        {
            viewType = VK_IMAGE_VIEW_TYPE_3D;
        }
        const VkImageViewCreateInfo view{
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .image = texture.Image,
            .viewType = viewType,
            .format = format,
            .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, layers },
        };
        if (const VkResult result = vk.vkCreateImageView(device, &view, nullptr, &texture.View); result != VK_SUCCESS)
        {
            DestroyTextureResources(texture);
            LogLine("vulkan: vkCreateImageView failed: {}", static_cast<int>(result));
            return;
        }
        // Textures stay ready to sample outside their uploads.
        Transition(UploadCommands(texture.SampledFrame), texture.Image, { VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, layers }, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        textures.insert_or_assign(handle.Value, texture);
    }

    VkCommandBuffer VulkanRenderer::UploadCommands(std::uint64_t used)
    {
        if (used == GetFrameIndex())
        {
            SuspendRendering();
            return frame->Commands;
        }
        if (!frame->UploadsBegun)
        {
            const VkCommandBufferBeginInfo begin{
                .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
            };
            vulkan->vkBeginCommandBuffer(frame->Uploads, &begin);
            frame->UploadsBegun = true;
            if (timestamps)
                vulkan->vkCmdResetQueryPool(frame->Uploads, timestamps, static_cast<std::uint32_t>(frame - slots.data()) * TimestampCount + UploadStart, 1);
            WriteTimestamp(frame->Uploads, UploadStart, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT);
        }
        return frame->Uploads;
    }

    void VulkanRenderer::UpdateTexture(TextureHandle handle, std::uint32_t level, std::uint32_t face, std::span<const std::byte> texels, std::uint32_t rowPitch)
    {
        const auto it = textures.find(handle.Value);
        if (it == textures.end() || !EnsureFrame())
        {
            return;
        }
        Texture& texture = it->second;
        const TextureDescription& description = texture.Description;
        const bool volume = description.Type == TextureType::Volume;
        if (level >= description.Levels || face >= (description.Type == TextureType::Cube ? 6u : 1u))
        {
            return;
        }
        const std::uint32_t width = std::max(description.Size.Width >> level, 1u);
        const std::uint32_t height = std::max(description.Size.Height >> level, 1u);
        const std::uint32_t depth = volume ? std::max(description.Depth >> level, 1u) : 1u;
        const BlockSize block = GetBlockSize(description.PixelFormat);
        const std::uint32_t rows = (height + block.Texels - 1) / block.Texels;
        const std::uint32_t minimumPitch = (width + block.Texels - 1) / block.Texels * block.Bytes;
        const VkDeviceSize size = VkDeviceSize{ rowPitch } * rows * depth;
        if (rowPitch < minimumPitch || rowPitch % block.Bytes != 0 || texels.size() < size)
        {
            LogLine("vulkan: texture upload short: {} bytes, pitch {}, level {} of {}x{}", texels.size(), rowPitch, level, description.Size.Width, description.Size.Height);
            return;
        }
        const StreamAllocation staging = Stream(size, 16);
        if (!staging.Buffer)
        {
            return;
        }
        std::memcpy(staging.Pointer, texels.data(), size);

        const VkCommandBuffer commands = UploadCommands(texture.SampledFrame);
        const VkImageSubresourceRange range{ VK_IMAGE_ASPECT_COLOR_BIT, level, 1, face, 1 };
        Transition(commands, texture.Image, range, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        const VkBufferImageCopy copy{
            .bufferOffset = staging.Offset,
            .bufferRowLength = rowPitch / block.Bytes * block.Texels,
            .bufferImageHeight = 0,
            .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, level, face, 1 },
            .imageOffset = { 0, 0, 0 },
            .imageExtent = { width, height, depth },
        };
        vulkan->vkCmdCopyBufferToImage(commands, staging.Buffer, texture.Image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
        Transition(commands, texture.Image, range, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        if (commands == frame->Commands)
        {
            ResumeRendering();
        }
    }

    void VulkanRenderer::DestroyTexture(TextureHandle handle)
    {
        const auto it = textures.find(handle.Value);
        if (it == textures.end())
        {
            return;
        }
        Defer([this, texture = it->second]() mutable
        {
            DestroyTextureResources(texture);
        });
        textures.erase(it);
    }

    void VulkanRenderer::DestroyTextureResources(Texture& texture)
    {
        const VulkanLoader& vk = *vulkan;
        if (texture.View)
        {
            vk.vkDestroyImageView(device, texture.View, nullptr);
        }
        if (texture.Image)
        {
            vk.vkDestroyImage(device, texture.Image, nullptr);
        }
        if (texture.Memory)
        {
            vk.vkFreeMemory(device, texture.Memory, nullptr);
        }
        texture = {};
    }

    void VulkanRenderer::CreateBuffer(BufferHandle handle, std::size_t size)
    {
        const VulkanLoader& vk = *vulkan;
        if (size == 0 || !EnsureFrame())
        {
            return;
        }
        Buffer buffer{ .Size = size };
        const VkBufferCreateInfo info{
            .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
            .size = size,
            .usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
            .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        };
        if (const VkResult result = vk.vkCreateBuffer(device, &info, nullptr, &buffer.Handle); result != VK_SUCCESS)
        {
            LogLine("vulkan: vkCreateBuffer failed: {}, {} bytes", static_cast<int>(result), size);
            return;
        }
        VkMemoryRequirements requirements;
        vk.vkGetBufferMemoryRequirements(device, buffer.Handle, &requirements);
        buffer.Memory = Allocate(requirements, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0);
        if (!buffer.Memory || vk.vkBindBufferMemory(device, buffer.Handle, buffer.Memory, 0) != VK_SUCCESS)
        {
            DestroyBufferResources(buffer);
            return;
        }
        buffers.insert_or_assign(handle.Value, buffer);
    }

    void VulkanRenderer::UpdateBuffer(BufferHandle handle, std::size_t offset, std::span<const std::byte> bytes)
    {
        const auto it = buffers.find(handle.Value);
        if (it == buffers.end() || bytes.empty() || offset + bytes.size() > it->second.Size || !EnsureFrame())
        {
            return;
        }
        Buffer& buffer = it->second;
        const StreamAllocation staging = Stream(bytes.size(), 16);
        if (!staging.Buffer)
        {
            return;
        }
        std::memcpy(staging.Pointer, bytes.data(), bytes.size());
        // After the reads recorded and submitted before, and before those after.
        const VkCommandBuffer commands = UploadCommands(buffer.ReadFrame);
        const auto barrier = [&](VkPipelineStageFlags2 sourceStages, VkAccessFlags2 source, VkPipelineStageFlags2 destinationStages, VkAccessFlags2 destination)
        {
            const VkBufferMemoryBarrier2 range{
                .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2,
                .srcStageMask = sourceStages,
                .srcAccessMask = source,
                .dstStageMask = destinationStages,
                .dstAccessMask = destination,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .buffer = buffer.Handle,
                .offset = offset,
                .size = bytes.size(),
            };
            const VkDependencyInfo dependency{
                .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
                .bufferMemoryBarrierCount = 1,
                .pBufferMemoryBarriers = &range,
            };
            vulkan->vkCmdPipelineBarrier2(commands, &dependency);
        };
        barrier(VK_PIPELINE_STAGE_2_VERTEX_ATTRIBUTE_INPUT_BIT, VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        const VkBufferCopy copy{ .srcOffset = staging.Offset, .dstOffset = offset, .size = bytes.size() };
        vulkan->vkCmdCopyBuffer(commands, staging.Buffer, buffer.Handle, 1, &copy);
        barrier(VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_VERTEX_ATTRIBUTE_INPUT_BIT, VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT);
        if (commands == frame->Commands)
        {
            ResumeRendering();
        }
    }

    void VulkanRenderer::DestroyBuffer(BufferHandle handle)
    {
        const auto it = buffers.find(handle.Value);
        if (it == buffers.end())
        {
            return;
        }
        Defer([this, buffer = it->second]() mutable
        {
            DestroyBufferResources(buffer);
        });
        buffers.erase(it);
    }

    void VulkanRenderer::DestroyBufferResources(Buffer& buffer)
    {
        const VulkanLoader& vk = *vulkan;
        if (buffer.Handle)
        {
            vk.vkDestroyBuffer(device, buffer.Handle, nullptr);
        }
        if (buffer.Memory)
        {
            vk.vkFreeMemory(device, buffer.Memory, nullptr);
        }
        buffer = {};
    }

    VkSampler VulkanRenderer::Sampler(const SamplerDescription& description)
    {
        if (const auto it = samplers.find(description); it != samplers.end())
        {
            return it->second;
        }
        const VkSamplerCreateInfo info{
            .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
            .magFilter = VulkanFilter(description.Magnify),
            .minFilter = VulkanFilter(description.Minify),
            .mipmapMode = description.Mipmap == MipmapMode::Linear ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST,
            .addressModeU = VulkanAddress(description.U),
            .addressModeV = VulkanAddress(description.V),
            .addressModeW = VulkanAddress(description.W),
            .mipLodBias = description.LevelBias,
            .anisotropyEnable = description.Anisotropy > 1 && capabilities.MaxAnisotropy > 1.0f ? VK_TRUE : VK_FALSE,
            .maxAnisotropy = std::clamp<float>(description.Anisotropy, 1.0f, capabilities.MaxAnisotropy),
            .minLod = 0.0f,
            // Level 0 alone where the texture is not mipmapped.
            .maxLod = description.Mipmap == MipmapMode::None ? 0.25f : VK_LOD_CLAMP_NONE,
            .borderColor = description.WhiteBorder ? VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE : VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK,
        };
        VkSampler sampler = VK_NULL_HANDLE;
        if (const VkResult result = vulkan->vkCreateSampler(device, &info, nullptr, &sampler); result != VK_SUCCESS)
        {
            Fail("vkCreateSampler", result);
        }
        samplers.emplace(description, sampler);
        return sampler;
    }
}
