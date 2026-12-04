#include "render/vulkan/VulkanPipelines.hpp"

#include "Log.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <iterator>
#include <system_error>

namespace blackout::render
{
    namespace
    {
        constexpr const char* s_CacheFile = "vulkan-pipelines.bin";
        constexpr const char* s_RecordFile = "vulkan-pipeline-records.bin";
        // The records file starts with these, and the size of a record, so that records of
        // another layout are not read.
        constexpr std::uint32_t s_RecordMagic = 0x52504F42; // BOPR
        constexpr std::uint32_t s_RecordVersion = 1;
        // Records of shaders not seen for a while are dropped past this many.
        constexpr std::size_t s_RecordLimit = 8192;

        VkFormat vertexFormat(VertexFormat format)
        {
            const std::uint32_t count = std::clamp<std::uint32_t>(format.Count, 1, 4) - 1;
            switch (format.Type)
            {
            case VertexComponent::Float32:
                return std::array{ VK_FORMAT_R32_SFLOAT, VK_FORMAT_R32G32_SFLOAT, VK_FORMAT_R32G32B32_SFLOAT, VK_FORMAT_R32G32B32A32_SFLOAT }[count];
            case VertexComponent::UNorm8:
                return std::array{ VK_FORMAT_R8_UNORM, VK_FORMAT_R8G8_UNORM, VK_FORMAT_R8G8B8_UNORM, VK_FORMAT_R8G8B8A8_UNORM }[count];
            case VertexComponent::UNorm8BGRA:
                return VK_FORMAT_B8G8R8A8_UNORM;
            case VertexComponent::SNorm16:
                return std::array{ VK_FORMAT_R16_SNORM, VK_FORMAT_R16G16_SNORM, VK_FORMAT_R16G16B16_SNORM, VK_FORMAT_R16G16B16A16_SNORM }[count];
            case VertexComponent::SInt16:
                return std::array{ VK_FORMAT_R16_SSCALED, VK_FORMAT_R16G16_SSCALED, VK_FORMAT_R16G16B16_SSCALED, VK_FORMAT_R16G16B16A16_SSCALED }[count];
            case VertexComponent::UInt32:
                return std::array{ VK_FORMAT_R32_UINT, VK_FORMAT_R32G32_UINT, VK_FORMAT_R32G32B32_UINT, VK_FORMAT_R32G32B32A32_UINT }[count];
            }
            return VK_FORMAT_UNDEFINED;
        }

        VkPrimitiveTopology vulkanTopology(Topology topology)
        {
            switch (topology)
            {
            case Topology::Points:
                return VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
            case Topology::Lines:
                return VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
            case Topology::LineStrip:
                return VK_PRIMITIVE_TOPOLOGY_LINE_STRIP;
            case Topology::Triangles:
                return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
            case Topology::TriangleStrip:
                return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
            case Topology::TriangleFan:
                return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN;
            }
            return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        }

        VkBlendFactor vulkanBlendFactor(BlendFactor factor)
        {
            switch (factor)
            {
            case BlendFactor::Zero:
                return VK_BLEND_FACTOR_ZERO;
            case BlendFactor::One:
                return VK_BLEND_FACTOR_ONE;
            case BlendFactor::SourceColor:
                return VK_BLEND_FACTOR_SRC_COLOR;
            case BlendFactor::InverseSourceColor:
                return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
            case BlendFactor::SourceAlpha:
                return VK_BLEND_FACTOR_SRC_ALPHA;
            case BlendFactor::InverseSourceAlpha:
                return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            case BlendFactor::DestinationAlpha:
                return VK_BLEND_FACTOR_DST_ALPHA;
            case BlendFactor::InverseDestinationAlpha:
                return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
            case BlendFactor::DestinationColor:
                return VK_BLEND_FACTOR_DST_COLOR;
            case BlendFactor::InverseDestinationColor:
                return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
            case BlendFactor::SourceAlphaSaturate:
                return VK_BLEND_FACTOR_SRC_ALPHA_SATURATE;
            case BlendFactor::ConstantColor:
                return VK_BLEND_FACTOR_CONSTANT_COLOR;
            case BlendFactor::InverseConstantColor:
                return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR;
            case BlendFactor::ConstantAlpha:
                return VK_BLEND_FACTOR_CONSTANT_ALPHA;
            case BlendFactor::InverseConstantAlpha:
                return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA;
            }
            return VK_BLEND_FACTOR_ONE;
        }

        VkBlendOp vulkanBlendOperation(BlendOperation operation)
        {
            switch (operation)
            {
            case BlendOperation::Add:
                return VK_BLEND_OP_ADD;
            case BlendOperation::Subtract:
                return VK_BLEND_OP_SUBTRACT;
            case BlendOperation::ReverseSubtract:
                return VK_BLEND_OP_REVERSE_SUBTRACT;
            case BlendOperation::Minimum:
                return VK_BLEND_OP_MIN;
            case BlendOperation::Maximum:
                return VK_BLEND_OP_MAX;
            }
            return VK_BLEND_OP_ADD;
        }

        // Whether a SPIR-V module decorates a variable as FragDepth.
        bool writesFragDepth(std::span<const std::uint32_t> code) noexcept
        {
            constexpr std::uint32_t decorate = 71;
            constexpr std::uint32_t builtIn = 11;
            constexpr std::uint32_t fragDepth = 22;
            // Instructions follow the five-word header, each giving its length in words.
            for (std::size_t at = 5; at < code.size();)
            {
                const std::uint32_t length = code[at] >> 16;
                if ((code[at] & 0xFFFF) == decorate && length >= 4 && at + 3 < code.size() && code[at + 2] == builtIn && code[at + 3] == fragDepth)
                {
                    return true;
                }
                at += std::max<std::uint32_t>(length, 1);
            }
            return false;
        }

        std::uint64_t contentHash(std::span<const std::uint32_t> code) noexcept
        {
            // FNV-1a over words.
            std::uint64_t hash = 0xCBF29CE484222325ull;
            for (const std::uint32_t word : code)
            {
                hash = (hash ^ word) * 0x100000001B3ull;
            }
            return hash ^ code.size();
        }

        // Writes a file beside path and renames it over, so that a crash leaves the old one
        // whole.
        void replaceFile(const std::filesystem::path& path, std::span<const char> data)
        {
            std::filesystem::path partial = path;
            partial += ".partial";
            {
                std::ofstream file(partial, std::ios::binary | std::ios::trunc);
                file.write(data.data(), static_cast<std::streamsize>(data.size()));
                if (!file)
                {
                    return;
                }
            }
            std::error_code error;
            std::filesystem::rename(partial, path, error);
        }

        std::vector<char> readFile(const std::filesystem::path& path)
        {
            std::ifstream file(path, std::ios::binary);
            return { std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
        }
    }

    std::size_t VulkanPipelines::RecordHash::operator()(const Record& record) const noexcept
    {
        return hashOf(record.Description) ^ (record.VertexShader * 0x9E3779B97F4A7C15ull) ^ record.FragmentShader;
    }

    VulkanPipelines::VulkanPipelines(const VulkanLoader& vulkan, const Settings& settings) :
        m_Vulkan(vulkan),
        m_Settings(settings)
    {
        loadCache();
        loadRecords();
        // The workers make pipelines ahead of draws; a draw that needs one first makes it.
        const std::uint32_t workers = std::clamp(std::thread::hardware_concurrency() / 4, 1u, 4u);
        for (std::uint32_t i = 0; i < workers; i++)
        {
            m_Workers.emplace_back([this](std::stop_token stop)
            {
                work(stop);
            });
        }
    }

    VulkanPipelines::~VulkanPipelines()
    {
        for (std::jthread& worker : m_Workers)
        {
            worker.request_stop();
        }
        m_QueueChanged.notify_all();
        m_Workers.clear();
        for (const auto& [description, entry] : m_Entries)
        {
            if (entry->Pipeline)
            {
                m_Vulkan.vkDestroyPipeline(m_Settings.Device, entry->Pipeline, nullptr);
            }
        }
        saveCache();
        saveRecords();
        if (m_Cache)
        {
            m_Vulkan.vkDestroyPipelineCache(m_Settings.Device, m_Cache, nullptr);
        }
    }

    void VulkanPipelines::addShader(ShaderHandle shader, VkShaderModule module, std::span<const std::uint32_t> code)
    {
        const std::uint64_t hash = contentHash(code);
        m_Shaders[shader.Value] = { module, hash, writesFragDepth(code) };
        m_ShadersByHash[hash] = shader;

        // The recorded pipelines this shader completes, made in the background.
        const auto [first, last] = m_Waiting.equal_range(hash);
        std::vector<Record> ready;
        for (auto it = first; it != last; ++it)
        {
            const Record& record = it->second;
            if (m_ShadersByHash.contains(record.VertexShader) && m_ShadersByHash.contains(record.FragmentShader))
            {
                ready.push_back(record);
            }
        }
        if (ready.empty())
        {
            return;
        }
        std::vector<Entry*> queued;
        for (const Record& record : ready)
        {
            // Each record waits under both of its shaders.
            for (const std::uint64_t key : { record.VertexShader, record.FragmentShader })
            {
                const auto [from, to] = m_Waiting.equal_range(key);
                for (auto it = from; it != to; ++it)
                {
                    if (it->second == record)
                    {
                        m_Waiting.erase(it);
                        break;
                    }
                }
            }
            m_Records[record] = true;
            PipelineDescription description = record.Description;
            description.VertexShader = m_ShadersByHash.at(record.VertexShader);
            description.FragmentShader = m_ShadersByHash.at(record.FragmentShader);
            if (!m_Entries.contains({ description }))
            {
                if (Entry* entry = addEntry({ description }, Progress::Queued))
                {
                    queued.push_back(entry);
                }
            }
        }
        {
            std::scoped_lock lock(m_QueueMutex);
            m_Queue.insert(m_Queue.end(), queued.begin(), queued.end());
        }
        m_QueueChanged.notify_all();
    }

    std::vector<VkPipeline> VulkanPipelines::removeShader(ShaderHandle shader)
    {
        std::vector<VkPipeline> pipelines;
        const auto it = m_Shaders.find(shader.Value);
        if (it == m_Shaders.end())
        {
            return pipelines;
        }
        const auto uses = [&](const PipelineDescription& description)
        {
            return description.VertexShader == shader || description.FragmentShader == shader;
        };
        // Queued entries leave the queue, and entries a worker is making are waited for,
        // before the module goes.
        {
            std::scoped_lock lock(m_QueueMutex);
            std::erase_if(m_Queue, [&](const Entry* entry)
            {
                return uses(entry->Description);
            });
        }
        std::erase_if(m_Entries, [&](const auto& item)
        {
            Entry& entry = *item.second;
            if (!uses(entry.Description))
            {
                return false;
            }
            Progress queued = Progress::Queued;
            if (!entry.State.compare_exchange_strong(queued, Progress::Made))
            {
                entry.State.wait(Progress::Making);
            }
            if (entry.Pipeline)
            {
                pipelines.push_back(entry.Pipeline);
            }
            return true;
        });
        if (const auto byHash = m_ShadersByHash.find(it->second.Hash); byHash != m_ShadersByHash.end() && byHash->second == shader)
        {
            m_ShadersByHash.erase(byHash);
        }
        m_Shaders.erase(it);
        return pipelines;
    }

    bool VulkanPipelines::replacesDepth(ShaderHandle fragmentShader) const
    {
        const auto it = m_Shaders.find(fragmentShader.Value);
        return it != m_Shaders.end() && it->second.ReplacesDepth;
    }

    VkPipeline VulkanPipelines::pipeline(const PipelineDescription& description, const DrawState& state)
    {
        EntryKey key{ description };
        if (replacesDepth(description.FragmentShader))
        {
            key.Depth = { .Fixed = true, .Test = state.DepthTest, .Write = state.DepthTest && state.DepthWrite, .Compare = state.DepthCompare };
        }
        if (const auto it = m_Entries.find(key); it != m_Entries.end())
        {
            Entry& entry = *it->second;
            if (entry.State.load(std::memory_order_acquire) != Progress::Made)
            {
                finish(entry);
            }
            return entry.Pipeline;
        }
        Entry* entry = addEntry(key, Progress::Making);
        if (!entry)
        {
            return VK_NULL_HANDLE;
        }
        make(*entry);
        entry->State.store(Progress::Made, std::memory_order_release);
        if (key.Depth.Fixed)
        {
            // Records keep descriptions alone; these few are made as they are needed.
            return entry->Pipeline;
        }
        // Recorded for later runs, failures too: a description the driver refuses is
        // refused again.
        Record record{
            .Description = description,
            .VertexShader = m_Shaders.at(description.VertexShader.Value).Hash,
            .FragmentShader = m_Shaders.at(description.FragmentShader.Value).Hash,
        };
        record.Description.VertexShader = {};
        record.Description.FragmentShader = {};
        m_Records[record] = true;
        return entry->Pipeline;
    }

    VulkanPipelines::Entry* VulkanPipelines::addEntry(const EntryKey& key, Progress state)
    {
        const PipelineDescription& description = key.Description;
        const auto vertex = m_Shaders.find(description.VertexShader.Value);
        const auto fragment = m_Shaders.find(description.FragmentShader.Value);
        if (vertex == m_Shaders.end() || fragment == m_Shaders.end())
        {
            return nullptr;
        }
        auto entry = std::make_unique<Entry>();
        entry->Description = description;
        entry->Depth = key.Depth;
        entry->VertexModule = vertex->second.Module;
        entry->FragmentModule = fragment->second.Module;
        entry->State.store(state, std::memory_order_relaxed);
        Entry* added = entry.get();
        m_Entries.emplace(key, std::move(entry));
        return added;
    }

    void VulkanPipelines::finish(Entry& entry) const
    {
        Progress queued = Progress::Queued;
        if (entry.State.compare_exchange_strong(queued, Progress::Making, std::memory_order_acquire))
        {
            make(entry);
            entry.State.store(Progress::Made, std::memory_order_release);
            entry.State.notify_all();
            return;
        }
        while (entry.State.load(std::memory_order_acquire) == Progress::Making)
        {
            entry.State.wait(Progress::Making, std::memory_order_acquire);
        }
    }

    void VulkanPipelines::work(std::stop_token stop)
    {
        while (true)
        {
            Entry* entry = nullptr;
            {
                std::unique_lock lock(m_QueueMutex);
                if (!m_QueueChanged.wait(lock, stop, [&]
                {
                    return !m_Queue.empty();
                }))
                {
                    return;
                }
                entry = m_Queue.front();
                m_Queue.pop_front();
                // Taken under the lock, so that removeShader sees every entry either queued
                // or being made.
                Progress queued = Progress::Queued;
                if (!entry->State.compare_exchange_strong(queued, Progress::Making, std::memory_order_acquire))
                {
                    continue;
                }
            }
            make(*entry);
            entry->State.store(Progress::Made, std::memory_order_release);
            entry->State.notify_all();
        }
    }

    void VulkanPipelines::make(Entry& entry) const
    {
        const PipelineDescription& description = entry.Description;
        const auto format = [&](Format pixels)
        {
            switch (pixels)
            {
            case Format::BGRA8:
                return m_Settings.ColorFormat;
            case Format::Depth16:
                return m_Settings.Depth16Format;
            case Format::Depth24Stencil8:
                return m_Settings.Depth24Stencil8Format;
            default:
                return VK_FORMAT_UNDEFINED;
            }
        };
        const std::array<VkPipelineShaderStageCreateInfo, 2> stages{ {
            { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = entry.VertexModule, .pName = "main" },
            { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = entry.FragmentModule, .pName = "main" },
        } };
        std::array<VkVertexInputBindingDescription, binding::MaxVertexAttributes> bindings{};
        std::array<VkVertexInputAttributeDescription, binding::MaxVertexAttributes> attributes{};
        for (std::uint32_t i = 0; i < description.BindingCount; i++)
        {
            bindings[i] = { i, description.Bindings[i].Stride, VK_VERTEX_INPUT_RATE_VERTEX };
        }
        for (std::uint32_t i = 0; i < description.AttributeCount; i++)
        {
            const VertexAttribute& attribute = description.Attributes[i];
            attributes[i] = { attribute.Location, attribute.Binding, vertexFormat(attribute.Format), attribute.Offset };
        }
        const VkPipelineVertexInputStateCreateInfo vertexInput{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
            .vertexBindingDescriptionCount = description.BindingCount,
            .pVertexBindingDescriptions = bindings.data(),
            .vertexAttributeDescriptionCount = description.AttributeCount,
            .pVertexAttributeDescriptions = attributes.data(),
        };
        const VkPipelineInputAssemblyStateCreateInfo inputAssembly{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
            .topology = vulkanTopology(description.PrimitiveTopology),
        };
        const VkPipelineViewportStateCreateInfo viewport{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
            .viewportCount = 1,
            .scissorCount = 1,
        };
        const VkPipelineRasterizationStateCreateInfo rasterization{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
            // The console clamps depth rather than clipping it at the near and far planes.
            .depthClampEnable = m_Settings.DepthClamp ? VK_TRUE : VK_FALSE,
            .polygonMode = VK_POLYGON_MODE_FILL,
            .lineWidth = 1.0f,
        };
        const VkPipelineMultisampleStateCreateInfo multisample{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
            .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
        };
        const FixedDepth& fixed = entry.Depth;
        const VkPipelineDepthStencilStateCreateInfo depthStencil{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
            .depthTestEnable = fixed.Test ? VK_TRUE : VK_FALSE,
            .depthWriteEnable = fixed.Write ? VK_TRUE : VK_FALSE,
            .depthCompareOp = vulkanCompare(fixed.Compare),
        };
        const BlendState& blend = description.Blend;
        const VkPipelineColorBlendAttachmentState attachment{
            .blendEnable = blend.Enable ? VK_TRUE : VK_FALSE,
            .srcColorBlendFactor = vulkanBlendFactor(blend.SourceColor),
            .dstColorBlendFactor = vulkanBlendFactor(blend.DestinationColor),
            .colorBlendOp = vulkanBlendOperation(blend.ColorOperation),
            .srcAlphaBlendFactor = vulkanBlendFactor(blend.SourceAlpha),
            .dstAlphaBlendFactor = vulkanBlendFactor(blend.DestinationAlpha),
            .alphaBlendOp = vulkanBlendOperation(blend.AlphaOperation),
            .colorWriteMask = blend.WriteMask,
        };
        const bool color = description.ColorFormat != Format::Unknown;
        const VkPipelineColorBlendStateCreateInfo colorBlend{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
            .attachmentCount = color ? 1u : 0u,
            .pAttachments = &attachment,
        };
        // The depth test, write and comparison come last, so that a pipeline fixing them
        // leaves them off the list.
        constexpr std::array dynamicStates{
            VK_DYNAMIC_STATE_VIEWPORT,
            VK_DYNAMIC_STATE_SCISSOR,
            VK_DYNAMIC_STATE_BLEND_CONSTANTS,
            VK_DYNAMIC_STATE_DEPTH_BIAS,
            VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK,
            VK_DYNAMIC_STATE_STENCIL_WRITE_MASK,
            VK_DYNAMIC_STATE_STENCIL_REFERENCE,
            VK_DYNAMIC_STATE_CULL_MODE,
            VK_DYNAMIC_STATE_FRONT_FACE,
            VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE,
            VK_DYNAMIC_STATE_STENCIL_OP,
            VK_DYNAMIC_STATE_DEPTH_BIAS_ENABLE,
            VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE,
            VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE,
            VK_DYNAMIC_STATE_DEPTH_COMPARE_OP,
        };
        constexpr std::uint32_t fixedDepthStates = 3;
        const VkPipelineDynamicStateCreateInfo dynamic{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
            .dynamicStateCount = static_cast<std::uint32_t>(dynamicStates.size()) - (fixed.Fixed ? fixedDepthStates : 0),
            .pDynamicStates = dynamicStates.data(),
        };
        const VkFormat colorFormat = format(description.ColorFormat);
        const VkFormat depthFormat = format(description.DepthFormat);
        const VkPipelineRenderingCreateInfo rendering{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
            .colorAttachmentCount = color ? 1u : 0u,
            .pColorAttachmentFormats = &colorFormat,
            .depthAttachmentFormat = depthFormat,
            .stencilAttachmentFormat = description.DepthFormat == Format::Depth24Stencil8 ? depthFormat : VK_FORMAT_UNDEFINED,
        };
        const VkGraphicsPipelineCreateInfo info{
            .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
            .pNext = &rendering,
            .stageCount = static_cast<std::uint32_t>(stages.size()),
            .pStages = stages.data(),
            .pVertexInputState = &vertexInput,
            .pInputAssemblyState = &inputAssembly,
            .pViewportState = &viewport,
            .pRasterizationState = &rasterization,
            .pMultisampleState = &multisample,
            .pDepthStencilState = &depthStencil,
            .pColorBlendState = &colorBlend,
            .pDynamicState = &dynamic,
            .layout = m_Settings.Layout,
        };
        VkPipeline pipeline = VK_NULL_HANDLE;
        if (const VkResult result = m_Vulkan.vkCreateGraphicsPipelines(m_Settings.Device, m_Cache, 1, &info, nullptr, &pipeline); result != VK_SUCCESS)
        {
            logLine("vulkan: vkCreateGraphicsPipelines failed with {}", static_cast<int>(result));
            pipeline = VK_NULL_HANDLE;
        }
        entry.Pipeline = pipeline;
    }

    void VulkanPipelines::loadCache()
    {
        std::vector<char> data;
        if (!m_Settings.Directory.empty())
        {
            data = readFile(m_Settings.Directory / s_CacheFile);
        }
        // The driver checks that the data is its own, and starts empty where it is not.
        const VkPipelineCacheCreateInfo info{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO,
            .initialDataSize = data.size(),
            .pInitialData = data.empty() ? nullptr : data.data(),
        };
        if (m_Vulkan.vkCreatePipelineCache(m_Settings.Device, &info, nullptr, &m_Cache) != VK_SUCCESS)
        {
            const VkPipelineCacheCreateInfo empty{ .sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO };
            m_Vulkan.vkCreatePipelineCache(m_Settings.Device, &empty, nullptr, &m_Cache);
        }
    }

    void VulkanPipelines::saveCache() const
    {
        if (!m_Cache || m_Settings.Directory.empty())
        {
            return;
        }
        std::size_t size = 0;
        if (m_Vulkan.vkGetPipelineCacheData(m_Settings.Device, m_Cache, &size, nullptr) != VK_SUCCESS || size == 0)
        {
            return;
        }
        std::vector<char> data(size);
        if (m_Vulkan.vkGetPipelineCacheData(m_Settings.Device, m_Cache, &size, data.data()) != VK_SUCCESS)
        {
            return;
        }
        replaceFile(m_Settings.Directory / s_CacheFile, std::span(data).first(size));
    }

    void VulkanPipelines::loadRecords()
    {
        if (m_Settings.Directory.empty())
        {
            return;
        }
        const std::vector<char> data = readFile(m_Settings.Directory / s_RecordFile);
        std::array<std::uint32_t, 3> header{};
        if (data.size() < sizeof(header))
        {
            return;
        }
        std::memcpy(header.data(), data.data(), sizeof(header));
        if (header != std::array<std::uint32_t, 3>{ s_RecordMagic, s_RecordVersion, static_cast<std::uint32_t>(sizeof(Record)) })
        {
            return;
        }
        for (std::size_t offset = sizeof(header); offset + sizeof(Record) <= data.size(); offset += sizeof(Record))
        {
            Record record;
            std::memcpy(&record, data.data() + offset, sizeof(Record));
            if (m_Records.emplace(record, false).second)
            {
                m_Waiting.emplace(record.VertexShader, record);
                m_Waiting.emplace(record.FragmentShader, record);
            }
        }
    }

    void VulkanPipelines::saveRecords() const
    {
        if (m_Settings.Directory.empty())
        {
            return;
        }
        // Earlier records this run did not use are the first to go.
        std::vector<const Record*> kept;
        std::vector<const Record*> unused;
        for (const auto& [record, used] : m_Records)
        {
            (used ? kept : unused).push_back(&record);
        }
        for (const Record* record : unused)
        {
            if (kept.size() >= s_RecordLimit)
            {
                break;
            }
            kept.push_back(record);
        }
        const std::array<std::uint32_t, 3> header{ s_RecordMagic, s_RecordVersion, static_cast<std::uint32_t>(sizeof(Record)) };
        std::vector<char> data(sizeof(header) + kept.size() * sizeof(Record));
        std::memcpy(data.data(), header.data(), sizeof(header));
        for (std::size_t i = 0; i < kept.size(); i++)
        {
            std::memcpy(data.data() + sizeof(header) + i * sizeof(Record), kept[i], sizeof(Record));
        }
        replaceFile(m_Settings.Directory / s_RecordFile, data);
    }
}
