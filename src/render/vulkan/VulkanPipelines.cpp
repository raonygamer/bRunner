#include "render/vulkan/VulkanPipelines.hpp"

#include "Log.hpp"
#include <brunner/platform/ThreadName.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <format>
#include <fstream>
#include <iterator>
#include <system_error>

namespace brunner::render
{
    namespace
    {
        constexpr const char* CacheFile = "vulkan-pipelines.bin";
        constexpr const char* RecordFile = "vulkan-pipeline-records.bin";
        // The records file starts with these, and the size of a record, so that records of
        // another layout are not read.
        constexpr std::uint32_t RecordMagic = 0x52504F42; // BOPR
        constexpr std::uint32_t RecordVersion = 1;
        // Records of shaders not seen for a while are dropped past this many.
        constexpr std::size_t RecordLimit = 8192;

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
            m_Workers.emplace_back([this, i](std::stop_token stop)
            {
                platform::nameThisThread(std::format("Shader Thread {}", i + 1));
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
        if (!m_Linked.empty())
        {
            logLine("vulkan: {} pipelines were linked for draws with fallback shaders", m_Linked.size());
        }
        // Linked pipelines go before the libraries they were linked from.
        for (const auto* pipelines : { &m_Linked, &m_InputLibraries, &m_OutputLibraries })
        {
            for (const auto& [description, pipeline] : *pipelines)
            {
                if (pipeline)
                {
                    m_Vulkan.vkDestroyPipeline(m_Settings.Device, pipeline, nullptr);
                }
            }
        }
        for (const auto& [shader, library] : m_Libraries)
        {
            if (library->Pipeline)
            {
                m_Vulkan.vkDestroyPipeline(m_Settings.Device, library->Pipeline, nullptr);
            }
        }
        saveCache();
        saveRecords();
        if (m_Cache)
        {
            m_Vulkan.vkDestroyPipelineCache(m_Settings.Device, m_Cache, nullptr);
        }
    }

    void VulkanPipelines::addShader(ShaderHandle shader, VkShaderModule module, std::span<const std::uint32_t> code, ShaderStage stage)
    {
        const std::uint64_t hash = contentHash(code);
        m_Shaders[shader.Value] = { module, hash, stage };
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
        std::vector<Job> queued;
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
            if (!m_Entries.contains(description))
            {
                if (Entry* entry = addEntry(description, Progress::Queued))
                {
                    queued.push_back({ .Pipeline = entry });
                }
            }
        }
        {
            std::scoped_lock lock(m_QueueMutex);
            m_Queue.insert(m_Queue.end(), queued.begin(), queued.end());
        }
        m_QueueChanged.notify_all();
    }

    void VulkanPipelines::prepareFallback(ShaderHandle shader)
    {
        const auto it = m_Shaders.find(shader.Value);
        if (!m_Settings.Libraries || it == m_Shaders.end() || m_Libraries.contains(shader.Value))
        {
            return;
        }
        auto library = std::make_unique<Library>();
        library->Module = it->second.Module;
        library->Stage = it->second.Stage;
        Library* added = library.get();
        m_Libraries.emplace(shader.Value, std::move(library));
        {
            std::scoped_lock lock(m_QueueMutex);
            m_Queue.push_front({ .ShaderLibrary = added });
        }
        m_QueueChanged.notify_one();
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
        const auto library = m_Libraries.find(shader.Value);
        {
            std::scoped_lock lock(m_QueueMutex);
            std::erase_if(m_Queue, [&](const Job& job)
            {
                return job.Pipeline ? uses(job.Pipeline->Description) : library != m_Libraries.end() && job.ShaderLibrary == library->second.get();
            });
        }
        std::erase_if(m_Linked, [&](const auto& item)
        {
            if (!uses(item.first))
            {
                return false;
            }
            if (item.second)
            {
                pipelines.push_back(item.second);
            }
            return true;
        });
        if (library != m_Libraries.end())
        {
            Progress queued = Progress::Queued;
            if (!library->second->State.compare_exchange_strong(queued, Progress::Made))
            {
                library->second->State.wait(Progress::Making);
            }
            if (library->second->Pipeline)
            {
                pipelines.push_back(library->second->Pipeline);
            }
            m_Libraries.erase(library);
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

    VkPipeline VulkanPipelines::pipeline(const PipelineDescription& description, bool wait)
    {
        if (const auto it = m_Entries.find(description); it != m_Entries.end())
        {
            Entry& entry = *it->second;
            if (entry.State.load(std::memory_order_acquire) != Progress::Made)
            {
                if (!wait)
                {
                    return VK_NULL_HANDLE;
                }
                finish(entry);
            }
            return entry.Pipeline;
        }
        Entry* entry = addEntry(description, wait ? Progress::Making : Progress::Queued);
        if (!entry)
        {
            return VK_NULL_HANDLE;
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
        if (!wait)
        {
            // Ahead of the records of earlier runs: a draw is waiting for this one.
            {
                std::scoped_lock lock(m_QueueMutex);
                m_Queue.push_front({ .Pipeline = entry });
            }
            m_QueueChanged.notify_one();
            return VK_NULL_HANDLE;
        }
        make(*entry);
        entry->State.store(Progress::Made, std::memory_order_release);
        return entry->Pipeline;
    }

    VulkanPipelines::Entry* VulkanPipelines::addEntry(const PipelineDescription& description, Progress state)
    {
        const auto vertex = m_Shaders.find(description.VertexShader.Value);
        const auto fragment = m_Shaders.find(description.FragmentShader.Value);
        if (vertex == m_Shaders.end() || fragment == m_Shaders.end())
        {
            return nullptr;
        }
        auto entry = std::make_unique<Entry>();
        entry->Description = description;
        entry->VertexModule = vertex->second.Module;
        entry->FragmentModule = fragment->second.Module;
        entry->State.store(state, std::memory_order_relaxed);
        Entry* added = entry.get();
        m_Entries.emplace(description, std::move(entry));
        return added;
    }

    template <typename Work>
    void VulkanPipelines::finish(Work& work) const
    {
        Progress queued = Progress::Queued;
        if (work.State.compare_exchange_strong(queued, Progress::Making, std::memory_order_acquire))
        {
            make(work);
            work.State.store(Progress::Made, std::memory_order_release);
            work.State.notify_all();
            return;
        }
        while (work.State.load(std::memory_order_acquire) == Progress::Making)
        {
            work.State.wait(Progress::Making, std::memory_order_acquire);
        }
    }

    void VulkanPipelines::work(std::stop_token stop)
    {
        while (true)
        {
            Job job;
            {
                std::unique_lock lock(m_QueueMutex);
                if (!m_QueueChanged.wait(lock, stop, [&]
                {
                    return !m_Queue.empty();
                }))
                {
                    return;
                }
                job = m_Queue.front();
                m_Queue.pop_front();
                // Taken under the lock, so that removeShader sees every job either queued
                // or being done.
                Progress queued = Progress::Queued;
                std::atomic<Progress>& state = job.Pipeline ? job.Pipeline->State : job.ShaderLibrary->State;
                if (!state.compare_exchange_strong(queued, Progress::Making, std::memory_order_acquire))
                {
                    continue;
                }
            }
            const auto run = [](const VulkanPipelines& pipelines, auto& work)
            {
                pipelines.make(work);
                work.State.store(Progress::Made, std::memory_order_release);
                work.State.notify_all();
            };
            if (job.Pipeline)
            {
                run(*this, *job.Pipeline);
            }
            else
            {
                run(*this, *job.ShaderLibrary);
            }
        }
    }

    // The state of a pipeline for description, for a whole pipeline or for its libraries.
    // It points into itself, so it stays where it is made.
    struct VulkanPipelines::Parts
    {
        Parts(const PipelineDescription& description, const Settings& settings, VkShaderModule vertex, VkShaderModule fragment)
        {
            const auto format = [&](Format pixels)
            {
                switch (pixels)
                {
                case Format::BGRA8:
                    return settings.ColorFormat;
                case Format::RGB10A2:
                    return VK_FORMAT_A2B10G10R10_UNORM_PACK32;
                case Format::Depth16:
                    return settings.Depth16Format;
                case Format::Depth24Stencil8:
                    return settings.Depth24Stencil8Format;
                default:
                    return VK_FORMAT_UNDEFINED;
                }
            };
            VertexStage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vertex, .pName = "main" };
            FragmentStage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = fragment, .pName = "main" };
            for (std::uint32_t i = 0; i < description.BindingCount; i++)
            {
                Bindings[i] = { i, description.Bindings[i].Stride, VK_VERTEX_INPUT_RATE_VERTEX };
            }
            for (std::uint32_t i = 0; i < description.AttributeCount; i++)
            {
                const VertexAttribute& attribute = description.Attributes[i];
                Attributes[i] = { attribute.Location, attribute.Binding, vertexFormat(attribute.Format), attribute.Offset };
            }
            VertexInput = {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
                .vertexBindingDescriptionCount = description.BindingCount,
                .pVertexBindingDescriptions = Bindings.data(),
                .vertexAttributeDescriptionCount = description.AttributeCount,
                .pVertexAttributeDescriptions = Attributes.data(),
            };
            InputAssembly = {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
                .topology = vulkanTopology(description.PrimitiveTopology),
            };
            Viewport = {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
                .viewportCount = 1,
                .scissorCount = 1,
            };
            Rasterization = {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
                // The console clamps depth rather than clipping it at the near and far planes.
                .depthClampEnable = settings.DepthClamp ? VK_TRUE : VK_FALSE,
                .polygonMode = VK_POLYGON_MODE_FILL,
                .lineWidth = 1.0f,
            };
            Multisample = {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
                .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
            };
            DepthStencil = { .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
            const BlendState& blend = description.Blend;
            Attachment = {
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
            ColorBlend = {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
                .attachmentCount = color ? 1u : 0u,
                .pAttachments = &Attachment,
            };
            ColorFormat = format(description.ColorFormat);
            const VkFormat depthFormat = format(description.DepthFormat);
            Rendering = {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
                .colorAttachmentCount = color ? 1u : 0u,
                .pColorAttachmentFormats = &ColorFormat,
                .depthAttachmentFormat = depthFormat,
                .stencilAttachmentFormat = description.DepthFormat == Format::Depth24Stencil8 ? depthFormat : VK_FORMAT_UNDEFINED,
            };
        }

        Parts(const Parts&) = delete;
        Parts& operator=(const Parts&) = delete;

        // The dynamic states of each part of a pipeline, as graphics pipeline libraries
        // divide it: pre-rasterization, fragment shader and fragment output state.
        static constexpr std::array PreRasterizationDynamic{
            VK_DYNAMIC_STATE_VIEWPORT,
            VK_DYNAMIC_STATE_SCISSOR,
            VK_DYNAMIC_STATE_DEPTH_BIAS,
            VK_DYNAMIC_STATE_CULL_MODE,
            VK_DYNAMIC_STATE_FRONT_FACE,
            VK_DYNAMIC_STATE_DEPTH_BIAS_ENABLE,
        };
        static constexpr std::array FragmentDynamic{
            VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK,
            VK_DYNAMIC_STATE_STENCIL_WRITE_MASK,
            VK_DYNAMIC_STATE_STENCIL_REFERENCE,
            VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE,
            VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE,
            VK_DYNAMIC_STATE_DEPTH_COMPARE_OP,
            VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE,
            VK_DYNAMIC_STATE_STENCIL_OP,
        };
        static constexpr std::array OutputDynamic{ VK_DYNAMIC_STATE_BLEND_CONSTANTS };

        static VkPipelineDynamicStateCreateInfo dynamic(std::span<const VkDynamicState> states)
        {
            return {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
                .dynamicStateCount = static_cast<std::uint32_t>(states.size()),
                .pDynamicStates = states.data(),
            };
        }

        VkPipelineShaderStageCreateInfo VertexStage{};
        VkPipelineShaderStageCreateInfo FragmentStage{};
        std::array<VkVertexInputBindingDescription, binding::MaxVertexAttributes> Bindings{};
        std::array<VkVertexInputAttributeDescription, binding::MaxVertexAttributes> Attributes{};
        VkPipelineVertexInputStateCreateInfo VertexInput{};
        VkPipelineInputAssemblyStateCreateInfo InputAssembly{};
        VkPipelineViewportStateCreateInfo Viewport{};
        VkPipelineRasterizationStateCreateInfo Rasterization{};
        VkPipelineMultisampleStateCreateInfo Multisample{};
        VkPipelineDepthStencilStateCreateInfo DepthStencil{};
        VkPipelineColorBlendAttachmentState Attachment{};
        VkPipelineColorBlendStateCreateInfo ColorBlend{};
        VkFormat ColorFormat = VK_FORMAT_UNDEFINED;
        VkPipelineRenderingCreateInfo Rendering{};
    };

    VkPipeline VulkanPipelines::create(const VkGraphicsPipelineCreateInfo& info, const char* what) const
    {
        VkPipeline pipeline = VK_NULL_HANDLE;
        if (const VkResult result = m_Vulkan.vkCreateGraphicsPipelines(m_Settings.Device, m_Cache, 1, &info, nullptr, &pipeline); result != VK_SUCCESS)
        {
            logLine("vulkan: making {} failed with {}", what, static_cast<int>(result));
            return VK_NULL_HANDLE;
        }
        return pipeline;
    }

    void VulkanPipelines::make(Entry& entry) const
    {
        Parts parts(entry.Description, m_Settings, entry.VertexModule, entry.FragmentModule);
        const std::array stages{ parts.VertexStage, parts.FragmentStage };
        std::vector<VkDynamicState> states(Parts::PreRasterizationDynamic.begin(), Parts::PreRasterizationDynamic.end());
        states.insert(states.end(), Parts::FragmentDynamic.begin(), Parts::FragmentDynamic.end());
        states.insert(states.end(), Parts::OutputDynamic.begin(), Parts::OutputDynamic.end());
        const VkPipelineDynamicStateCreateInfo dynamic = Parts::dynamic(states);
        const VkGraphicsPipelineCreateInfo info{
            .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
            .pNext = &parts.Rendering,
            .stageCount = static_cast<std::uint32_t>(stages.size()),
            .pStages = stages.data(),
            .pVertexInputState = &parts.VertexInput,
            .pInputAssemblyState = &parts.InputAssembly,
            .pViewportState = &parts.Viewport,
            .pRasterizationState = &parts.Rasterization,
            .pMultisampleState = &parts.Multisample,
            .pDepthStencilState = &parts.DepthStencil,
            .pColorBlendState = &parts.ColorBlend,
            .pDynamicState = &dynamic,
            .layout = m_Settings.Layout,
        };
        entry.Pipeline = create(info, "a pipeline");
    }

    void VulkanPipelines::make(Library& library) const
    {
        // A shader's state does not depend on the rest of the description.
        const PipelineDescription none;
        const bool vertex = library.Stage == ShaderStage::Vertex;
        Parts parts(none, m_Settings, library.Module, library.Module);
        const VkGraphicsPipelineLibraryCreateInfoEXT part{
            .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT,
            .pNext = &parts.Rendering,
            // Enumerators are signed where the compiler follows the Microsoft ABI.
            .flags = static_cast<VkGraphicsPipelineLibraryFlagsEXT>(vertex ? VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT : VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_SHADER_BIT_EXT),
        };
        const VkPipelineDynamicStateCreateInfo dynamic = vertex ? Parts::dynamic(Parts::PreRasterizationDynamic) : Parts::dynamic(Parts::FragmentDynamic);
        const VkGraphicsPipelineCreateInfo info{
            .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
            .pNext = &part,
            .flags = VK_PIPELINE_CREATE_LIBRARY_BIT_KHR,
            .stageCount = 1,
            .pStages = vertex ? &parts.VertexStage : &parts.FragmentStage,
            .pViewportState = vertex ? &parts.Viewport : nullptr,
            .pRasterizationState = vertex ? &parts.Rasterization : nullptr,
            .pMultisampleState = vertex ? nullptr : &parts.Multisample,
            .pDepthStencilState = vertex ? nullptr : &parts.DepthStencil,
            .pDynamicState = &dynamic,
            .layout = m_Settings.Layout,
        };
        library.Pipeline = create(info, "a shader library");
    }

    VkPipeline VulkanPipelines::inputLibrary(const PipelineDescription& description)
    {
        // Keyed on the vertex input state alone.
        PipelineDescription key;
        key.PrimitiveTopology = description.PrimitiveTopology;
        key.AttributeCount = description.AttributeCount;
        key.BindingCount = description.BindingCount;
        std::copy_n(description.Attributes.begin(), description.AttributeCount, key.Attributes.begin());
        std::copy_n(description.Bindings.begin(), description.BindingCount, key.Bindings.begin());
        const auto [it, inserted] = m_InputLibraries.try_emplace(key);
        if (inserted)
        {
            Parts parts(key, m_Settings, VK_NULL_HANDLE, VK_NULL_HANDLE);
            const VkGraphicsPipelineLibraryCreateInfoEXT part{
                .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT,
                .flags = VK_GRAPHICS_PIPELINE_LIBRARY_VERTEX_INPUT_INTERFACE_BIT_EXT,
            };
            const VkGraphicsPipelineCreateInfo info{
                .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                .pNext = &part,
                .flags = VK_PIPELINE_CREATE_LIBRARY_BIT_KHR,
                .pVertexInputState = &parts.VertexInput,
                .pInputAssemblyState = &parts.InputAssembly,
            };
            it->second = create(info, "a vertex input library");
        }
        return it->second;
    }

    VkPipeline VulkanPipelines::outputLibrary(const PipelineDescription& description)
    {
        // Keyed on the output state alone.
        PipelineDescription key;
        key.Blend = description.Blend;
        key.ColorFormat = description.ColorFormat;
        key.DepthFormat = description.DepthFormat;
        const auto [it, inserted] = m_OutputLibraries.try_emplace(key);
        if (inserted)
        {
            Parts parts(key, m_Settings, VK_NULL_HANDLE, VK_NULL_HANDLE);
            const VkGraphicsPipelineLibraryCreateInfoEXT part{
                .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT,
                .pNext = &parts.Rendering,
                .flags = VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_OUTPUT_INTERFACE_BIT_EXT,
            };
            const VkPipelineDynamicStateCreateInfo dynamic = Parts::dynamic(Parts::OutputDynamic);
            const VkGraphicsPipelineCreateInfo info{
                .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                .pNext = &part,
                .flags = VK_PIPELINE_CREATE_LIBRARY_BIT_KHR,
                .pMultisampleState = &parts.Multisample,
                .pColorBlendState = &parts.ColorBlend,
                .pDynamicState = &dynamic,
            };
            it->second = create(info, "an output library");
        }
        return it->second;
    }

    VkPipeline VulkanPipelines::linked(const PipelineDescription& description)
    {
        if (!m_Settings.Libraries)
        {
            return VK_NULL_HANDLE;
        }
        if (const auto it = m_Linked.find(description); it != m_Linked.end())
        {
            return it->second;
        }
        const auto vertex = m_Libraries.find(description.VertexShader.Value);
        const auto fragment = m_Libraries.find(description.FragmentShader.Value);
        if (vertex == m_Libraries.end() || fragment == m_Libraries.end())
        {
            return VK_NULL_HANDLE;
        }
        // Made ahead on the workers; only the first draws can find them unfinished.
        finish(*vertex->second);
        finish(*fragment->second);
        const std::array libraries{ inputLibrary(description), vertex->second->Pipeline, fragment->second->Pipeline, outputLibrary(description) };
        VkPipeline pipeline = VK_NULL_HANDLE;
        if (std::ranges::none_of(libraries, [](VkPipeline library)
        {
            return library == VK_NULL_HANDLE;
        }))
        {
            const VkPipelineLibraryCreateInfoKHR linking{
                .sType = VK_STRUCTURE_TYPE_PIPELINE_LIBRARY_CREATE_INFO_KHR,
                .libraryCount = static_cast<std::uint32_t>(libraries.size()),
                .pLibraries = libraries.data(),
            };
            const VkGraphicsPipelineCreateInfo info{
                .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                .pNext = &linking,
                .layout = m_Settings.Layout,
            };
            pipeline = create(info, "a linked pipeline");
        }
        m_Linked.emplace(description, pipeline);
        return pipeline;
    }

    void VulkanPipelines::loadCache()
    {
        std::vector<char> data;
        if (!m_Settings.Directory.empty())
        {
            data = readFile(m_Settings.Directory / CacheFile);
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
        replaceFile(m_Settings.Directory / CacheFile, std::span(data).first(size));
    }

    void VulkanPipelines::loadRecords()
    {
        if (m_Settings.Directory.empty())
        {
            return;
        }
        const std::vector<char> data = readFile(m_Settings.Directory / RecordFile);
        std::array<std::uint32_t, 3> header{};
        if (data.size() < sizeof(header))
        {
            return;
        }
        std::memcpy(header.data(), data.data(), sizeof(header));
        if (header != std::array<std::uint32_t, 3>{ RecordMagic, RecordVersion, static_cast<std::uint32_t>(sizeof(Record)) })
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
            if (kept.size() >= RecordLimit)
            {
                break;
            }
            kept.push_back(record);
        }
        const std::array<std::uint32_t, 3> header{ RecordMagic, RecordVersion, static_cast<std::uint32_t>(sizeof(Record)) };
        std::vector<char> data(sizeof(header) + kept.size() * sizeof(Record));
        std::memcpy(data.data(), header.data(), sizeof(header));
        for (std::size_t i = 0; i < kept.size(); i++)
        {
            std::memcpy(data.data() + sizeof(header) + i * sizeof(Record), kept[i], sizeof(Record));
        }
        replaceFile(m_Settings.Directory / RecordFile, data);
    }
}
