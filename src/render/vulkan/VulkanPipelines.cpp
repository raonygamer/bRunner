#include "render/vulkan/VulkanPipelines.hpp"

#include <runner/Log.hpp>
#include <runner/platform/ThreadName.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <format>
#include <fstream>
#include <iterator>
#include <system_error>

namespace runner::render
{
    namespace
    {
        /// Driver-specific binary cache name within the configured folder.
        constexpr const char* CacheFile = "vulkan-pipelines.bin";
        /// Pipeline description file used to schedule work on subsequent runs.
        constexpr const char* RecordFile = "vulkan-pipeline-records.bin";
        /// Signature checked alongside the file version and record size before loading.
        constexpr std::uint32_t RecordMagic = 0x52504F42; // BOPR
        constexpr std::uint32_t RecordVersion = 2;        ///< Serialization version used to reject incompatible record layouts.
        /// Target bound for saved records after retaining all descriptions used this run.
        constexpr std::size_t RecordLimit = 8192;

        /// Maps an attribute encoding to Vulkan's vertex fetch format.
        ///
        /// @param format Vertex attribute component type and count.
        /// @return Format with the component count clamped to one through four, always four for BGRA, or
        ///         VK_FORMAT_UNDEFINED for an unknown encoding.
        VkFormat ToVkFormat(VertexFormat format)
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

        /// Selects the input assembly topology.
        ///
        /// @param topology Assembly rule selected by the draw.
        /// @return Corresponding Vulkan topology, defaulting to independent triangles.
        VkPrimitiveTopology VulkanTopology(Topology topology)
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

        /// Translates a colour or alpha multiplier.
        ///
        /// @param factor Multiplier selected by the portable blend state.
        /// @return Vulkan factor, defaulting to a unit multiplier.
        VkBlendFactor VulkanBlendFactor(BlendFactor factor)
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

        /// Translates the rule for combining source and destination channels.
        ///
        /// @param operation Colour or alpha combination rule.
        /// @return Vulkan operation, defaulting to addition.
        VkBlendOp VulkanBlendOperation(BlendOperation operation)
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

        /// Identifies shader contents independently of per-run handles.
        ///
        /// @param code SPIR-V words of the registered module.
        /// @return 64-bit FNV-1a hash over words combined with the word count.
        std::uint64_t ContentHash(std::span<const std::uint32_t> code) noexcept
        {
            // FNV-1a over words.
            std::uint64_t hash = 0xCBF29CE484222325ull;
            for (const std::uint32_t word : code)
            {
                hash = (hash ^ word) * 0x100000001B3ull;
            }
            return hash ^ code.size();
        }

        /// Writes a sibling partial file before replacing the cache so an interrupted write leaves the earlier
        /// file intact.
        ///
        /// A failed write or rename leaves the existing destination in place.
        ///
        /// @param path Final cache file path.
        /// @param data Complete replacement contents.
        void ReplaceFile(const std::filesystem::path& path, std::span<const char> data)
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

        /// Reads cache bytes without interpreting their layout.
        ///
        /// @param path Final cache file path.
        /// @return Bytes read, empty if the file cannot be opened or contains no data.
        std::vector<char> ReadFile(const std::filesystem::path& path)
        {
            std::ifstream file(path, std::ios::binary);
            return { std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
        }
    }

    std::size_t VulkanPipelines::RecordHash::operator()(const Record& record) const noexcept
    {
        return HashOf(record.Description) ^ (record.VertexShader * 0x9E3779B97F4A7C15ull) ^ record.FragmentShader;
    }

    VulkanPipelines::VulkanPipelines(const VulkanLoader& loader, const Settings& deviceSettings) :
        vulkan(loader),
        settings(deviceSettings)
    {
        LoadCache();
        LoadRecords();
        // The workers make pipelines ahead of draws; a draw that needs one first makes it.
        const std::uint32_t workerCount = std::clamp(std::thread::hardware_concurrency() / 4, 1u, 4u);
        for (std::uint32_t i = 0; i < workerCount; i++)
        {
            workers.emplace_back([this, i](std::stop_token stop)
            {
                platform::NameThisThread(std::format("Shader Thread {}", i + 1));
                RunWorker(stop);
            });
        }
    }

    VulkanPipelines::~VulkanPipelines()
    {
        for (std::jthread& worker : workers)
        {
            worker.request_stop();
        }
        queueChanged.notify_all();
        workers.clear();
        for (const auto& [description, entry] : entries)
        {
            if (entry->Pipeline)
            {
                vulkan.vkDestroyPipeline(settings.Device, entry->Pipeline, nullptr);
            }
        }
        if (!linked.empty())
        {
            LogLine("vulkan: {} pipelines linked for fallback shaders", linked.size());
        }
        // Linked pipelines go before the libraries they were linked from.
        for (const auto* pipelines : { &linked, &inputLibraries, &outputLibraries })
        {
            for (const auto& [description, pipeline] : *pipelines)
            {
                if (pipeline)
                {
                    vulkan.vkDestroyPipeline(settings.Device, pipeline, nullptr);
                }
            }
        }
        for (const auto& [shader, library] : libraries)
        {
            if (library->Pipeline)
            {
                vulkan.vkDestroyPipeline(settings.Device, library->Pipeline, nullptr);
            }
        }
        SaveCache();
        SaveRecords();
        if (cache)
        {
            vulkan.vkDestroyPipelineCache(settings.Device, cache, nullptr);
        }
    }

    void VulkanPipelines::AddShader(ShaderHandle shader, VkShaderModule module, std::span<const std::uint32_t> code, ShaderStage stage)
    {
        const std::uint64_t hash = ContentHash(code);
        shaders[shader.Value] = { module, hash, stage };
        shadersByHash[hash] = shader;

        // The recorded pipelines this shader completes, made in the background.
        const auto [first, last] = waiting.equal_range(hash);
        std::vector<Record> ready;
        for (auto it = first; it != last; ++it)
        {
            const Record& record = it->second;
            if (shadersByHash.contains(record.VertexShader) && shadersByHash.contains(record.FragmentShader))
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
                const auto [from, to] = waiting.equal_range(key);
                for (auto it = from; it != to; ++it)
                {
                    if (it->second == record)
                    {
                        waiting.erase(it);
                        break;
                    }
                }
            }
            records[record] = true;
            PipelineDescription description = record.Description;
            description.VertexShader = shadersByHash.at(record.VertexShader);
            description.FragmentShader = shadersByHash.at(record.FragmentShader);
            if (!entries.contains(description))
            {
                if (Entry* entry = AddEntry(description, Progress::Queued))
                {
                    queued.push_back({ .Pipeline = entry });
                }
            }
        }
        {
            std::scoped_lock lock(queueMutex);
            queue.insert(queue.end(), queued.begin(), queued.end());
        }
        queueChanged.notify_all();
    }

    void VulkanPipelines::PrepareFallback(ShaderHandle shader)
    {
        const auto it = shaders.find(shader.Value);
        if (!settings.Libraries || it == shaders.end() || libraries.contains(shader.Value))
        {
            return;
        }
        auto library = std::make_unique<Library>();
        library->Module = it->second.Module;
        library->Stage = it->second.Stage;
        Library* added = library.get();
        libraries.emplace(shader.Value, std::move(library));
        {
            std::scoped_lock lock(queueMutex);
            queue.push_front({ .ShaderLibrary = added });
        }
        queueChanged.notify_one();
    }

    std::vector<VkPipeline> VulkanPipelines::RemoveShader(ShaderHandle shader)
    {
        std::vector<VkPipeline> pipelines;
        const auto it = shaders.find(shader.Value);
        if (it == shaders.end())
        {
            return pipelines;
        }
        const auto uses = [&](const PipelineDescription& description)
        {
            return description.VertexShader == shader || description.FragmentShader == shader;
        };
        // Queued entries leave the queue, and entries a worker is making are waited for,
        // before the module goes.
        const auto library = libraries.find(shader.Value);
        {
            std::scoped_lock lock(queueMutex);
            std::erase_if(queue, [&](const Job& job)
            {
                return job.Pipeline ? uses(job.Pipeline->Description) : library != libraries.end() && job.ShaderLibrary == library->second.get();
            });
        }
        std::erase_if(linked, [&](const auto& item)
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
        if (library != libraries.end())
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
            libraries.erase(library);
        }
        std::erase_if(entries, [&](const auto& item)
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
        if (const auto byHash = shadersByHash.find(it->second.Hash); byHash != shadersByHash.end() && byHash->second == shader)
        {
            shadersByHash.erase(byHash);
        }
        shaders.erase(it);
        return pipelines;
    }

    VkPipeline VulkanPipelines::Pipeline(const PipelineDescription& description, bool wait)
    {
        if (const auto it = entries.find(description); it != entries.end())
        {
            Entry& entry = *it->second;
            if (entry.State.load(std::memory_order_acquire) != Progress::Made)
            {
                if (!wait)
                {
                    return VK_NULL_HANDLE;
                }
                Finish(entry);
            }
            return entry.Pipeline;
        }
        Entry* entry = AddEntry(description, wait ? Progress::Making : Progress::Queued);
        if (!entry)
        {
            return VK_NULL_HANDLE;
        }
        // Recorded for later runs, failures too: a description the driver refuses is
        // refused again.
        Record record{
            .Description = description,
            .VertexShader = shaders.at(description.VertexShader.Value).Hash,
            .FragmentShader = shaders.at(description.FragmentShader.Value).Hash,
        };
        record.Description.VertexShader = {};
        record.Description.FragmentShader = {};
        records[record] = true;
        if (!wait)
        {
            // Ahead of the records of earlier runs: a draw is waiting for this one.
            {
                std::scoped_lock lock(queueMutex);
                queue.push_front({ .Pipeline = entry });
            }
            queueChanged.notify_one();
            return VK_NULL_HANDLE;
        }
        Make(*entry);
        entry->State.store(Progress::Made, std::memory_order_release);
        return entry->Pipeline;
    }

    VulkanPipelines::Entry* VulkanPipelines::AddEntry(const PipelineDescription& description, Progress state)
    {
        const auto vertex = shaders.find(description.VertexShader.Value);
        const auto fragment = shaders.find(description.FragmentShader.Value);
        if (vertex == shaders.end() || fragment == shaders.end())
        {
            return nullptr;
        }
        auto entry = std::make_unique<Entry>();
        entry->Description = description;
        entry->VertexModule = vertex->second.Module;
        entry->FragmentModule = fragment->second.Module;
        entry->State.store(state, std::memory_order_relaxed);
        Entry* added = entry.get();
        entries.emplace(description, std::move(entry));
        return added;
    }

    template <typename WorkItem>
    void VulkanPipelines::Finish(WorkItem& work) const
    {
        Progress queued = Progress::Queued;
        if (work.State.compare_exchange_strong(queued, Progress::Making, std::memory_order_acquire))
        {
            Make(work);
            work.State.store(Progress::Made, std::memory_order_release);
            work.State.notify_all();
            return;
        }
        while (work.State.load(std::memory_order_acquire) == Progress::Making)
        {
            work.State.wait(Progress::Making, std::memory_order_acquire);
        }
    }

    void VulkanPipelines::RunWorker(std::stop_token stop)
    {
        while (true)
        {
            Job job;
            {
                std::unique_lock lock(queueMutex);
                if (!queueChanged.wait(lock, stop, [&]
                {
                    return !queue.empty();
                }))
                {
                    return;
                }
                job = queue.front();
                queue.pop_front();
                // Taken under the lock, so that RemoveShader sees every job either queued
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
                pipelines.Make(work);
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

    /// Owns Vulkan creation records for a complete pipeline or a subset used in a library.
    ///
    /// @note Several structures point into this object. Keep it at its original address until the driver call
    ///       finishes.
    struct VulkanPipelines::Parts
    {
        /// Translates portable state and shader modules into native records sharing this object's storage.
        ///
        /// @param description Pipeline state and attachment formats to translate.
        /// @param settings Device-specific format choices and features.
        /// @param vertex Vertex input module for the shader stage, unused for state-only libraries.
        /// @param fragment Fragment shader module, unused for state-only libraries.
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
                case Format::RGBA16:
                    return VK_FORMAT_R16G16B16A16_UNORM;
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
                Attributes[i] = { attribute.Location, attribute.Binding, ToVkFormat(attribute.Format), attribute.Offset };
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
                .topology = VulkanTopology(description.PrimitiveTopology),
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
                .rasterizationSamples = static_cast<VkSampleCountFlagBits>(description.Samples),
            };
            DepthStencil = { .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
            const BlendState& blend = description.Blend;
            Attachments[0] = {
                .blendEnable = blend.Enable ? VK_TRUE : VK_FALSE,
                .srcColorBlendFactor = VulkanBlendFactor(blend.SourceColor),
                .dstColorBlendFactor = VulkanBlendFactor(blend.DestinationColor),
                .colorBlendOp = VulkanBlendOperation(blend.ColorOperation),
                .srcAlphaBlendFactor = VulkanBlendFactor(blend.SourceAlpha),
                .dstAlphaBlendFactor = VulkanBlendFactor(blend.DestinationAlpha),
                .alphaBlendOp = VulkanBlendOperation(blend.AlphaOperation),
                .colorWriteMask = blend.WriteMask,
            };
            const bool color = description.ColorFormat != Format::Unknown;
            const std::uint32_t colors = color ? (description.MaterialFormat != Format::Unknown ? 2u : 1u) : 0u;
            Attachments[1] = { .colorWriteMask = description.MaterialWriteMask };
            ColorBlend = {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
                .attachmentCount = colors,
                .pAttachments = Attachments.data(),
            };
            ColorFormats = { format(description.ColorFormat), format(description.MaterialFormat) };
            const VkFormat depthFormat = format(description.DepthFormat);
            Rendering = {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
                .colorAttachmentCount = colors,
                .pColorAttachmentFormats = ColorFormats.data(),
                .depthAttachmentFormat = depthFormat,
                .stencilAttachmentFormat = description.DepthFormat == Format::Depth24Stencil8 ? depthFormat : VK_FORMAT_UNDEFINED,
            };
        }

        /// Prevents a copy whose pointers would still reference the original storage.
        Parts(const Parts&) = delete;
        /// Prevents replacing the backing arrays while native records refer to them.
        Parts& operator=(const Parts&) = delete;

        /// Per-draw viewport, scissor, culling, front face and bias state.
        static constexpr std::array PreRasterizationDynamic{
            VK_DYNAMIC_STATE_VIEWPORT,
            VK_DYNAMIC_STATE_SCISSOR,
            VK_DYNAMIC_STATE_DEPTH_BIAS,
            VK_DYNAMIC_STATE_CULL_MODE,
            VK_DYNAMIC_STATE_FRONT_FACE,
            VK_DYNAMIC_STATE_DEPTH_BIAS_ENABLE,
        };
        /// Per-draw depth and stencil tests, masks and operations.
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
        /// Blend constants supplied when recording the draw.
        static constexpr std::array OutputDynamic{ VK_DYNAMIC_STATE_BLEND_CONSTANTS };

        /// Builds a view of the dynamic states used by a pipeline or library.
        ///
        /// @param states Dynamic values the draw will set in the command buffer.
        /// @return Creation record borrowing the supplied state array.
        /// @note Keep @p states alive until the driver consumes the result.
        static VkPipelineDynamicStateCreateInfo Dynamic(std::span<const VkDynamicState> states)
        {
            return {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
                .dynamicStateCount = static_cast<std::uint32_t>(states.size()),
                .pDynamicStates = states.data(),
            };
        }

        VkPipelineShaderStageCreateInfo VertexStage{};   ///< Vertex module and its main entry point.
        VkPipelineShaderStageCreateInfo FragmentStage{}; ///< Fragment module and its main entry point.
        /// Native per-vertex stream strides referenced by VertexInput.
        std::array<VkVertexInputBindingDescription, binding::MaxVertexAttributes> Bindings{};
        /// Native shader input mappings referenced by VertexInput.
        std::array<VkVertexInputAttributeDescription, binding::MaxVertexAttributes> Attributes{};
        VkPipelineVertexInputStateCreateInfo VertexInput{};     ///< Active binding and attribute ranges in this object.
        VkPipelineInputAssemblyStateCreateInfo InputAssembly{}; ///< Primitive topology used to group incoming vertices.
        VkPipelineViewportStateCreateInfo Viewport{};           ///< Counts for one dynamic viewport and one dynamic scissor.
        /// Filled polygons with optional depth clamp for console clipping behaviour.
        VkPipelineRasterizationStateCreateInfo Rasterization{};
        VkPipelineMultisampleStateCreateInfo Multisample{}; ///< Single-sample rasterization settings.
        /// Base record for the dynamically specified depth and stencil tests.
        VkPipelineDepthStencilStateCreateInfo DepthStencil{};
        /// Colour blending and write mask for the colour target, and the write mask for the material target.
        std::array<VkPipelineColorBlendAttachmentState, 2> Attachments{};
        /// Blend configuration pointing to Attachments when a colour target is present.
        VkPipelineColorBlendStateCreateInfo ColorBlend{};
        /// Native colour and material formats referenced by Rendering.
        std::array<VkFormat, 2> ColorFormats{ VK_FORMAT_UNDEFINED, VK_FORMAT_UNDEFINED };
        /// Dynamic rendering formats for colour, depth and any stencil aspect.
        VkPipelineRenderingCreateInfo Rendering{};
    };

    VkPipeline VulkanPipelines::Create(const VkGraphicsPipelineCreateInfo& info, const char* what) const
    {
        VkPipeline pipeline = VK_NULL_HANDLE;
        if (const VkResult result = vulkan.vkCreateGraphicsPipelines(settings.Device, cache, 1, &info, nullptr, &pipeline); result != VK_SUCCESS)
        {
            LogLine("vulkan: {} creation failed: {}", what, static_cast<int>(result));
            return VK_NULL_HANDLE;
        }
        return pipeline;
    }

    void VulkanPipelines::Make(Entry& entry) const
    {
        Parts parts(entry.Description, settings, entry.VertexModule, entry.FragmentModule);
        const std::array stages{ parts.VertexStage, parts.FragmentStage };
        std::vector<VkDynamicState> states(Parts::PreRasterizationDynamic.begin(), Parts::PreRasterizationDynamic.end());
        states.insert(states.end(), Parts::FragmentDynamic.begin(), Parts::FragmentDynamic.end());
        states.insert(states.end(), Parts::OutputDynamic.begin(), Parts::OutputDynamic.end());
        const VkPipelineDynamicStateCreateInfo dynamic = Parts::Dynamic(states);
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
            .layout = settings.Layout,
        };
        entry.Pipeline = Create(info, "a pipeline");
    }

    void VulkanPipelines::Make(Library& library) const
    {
        // A shader's state does not depend on the rest of the description.
        const PipelineDescription none;
        const bool vertex = library.Stage == ShaderStage::Vertex;
        Parts parts(none, settings, library.Module, library.Module);
        const VkGraphicsPipelineLibraryCreateInfoEXT part{
            .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT,
            .pNext = &parts.Rendering,
            // Enumerators are signed where the compiler follows the Microsoft ABI.
            .flags = static_cast<VkGraphicsPipelineLibraryFlagsEXT>(vertex ? VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT : VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_SHADER_BIT_EXT),
        };
        const VkPipelineDynamicStateCreateInfo dynamic = vertex ? Parts::Dynamic(Parts::PreRasterizationDynamic) : Parts::Dynamic(Parts::FragmentDynamic);
        const VkGraphicsPipelineCreateInfo info{
            .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
            .pNext = &part,
            .flags = VK_PIPELINE_CREATE_LIBRARY_BIT_KHR,
            .stageCount = 1,
            .pStages = vertex ? &parts.VertexStage : &parts.FragmentStage,
            .pViewportState = vertex ? &parts.Viewport : nullptr,
            .pRasterizationState = vertex ? &parts.Rasterization : nullptr,
            // No sample shading. Dynamic rendering takes this state from the output library.
            .pMultisampleState = nullptr,
            .pDepthStencilState = vertex ? nullptr : &parts.DepthStencil,
            .pDynamicState = &dynamic,
            .layout = settings.Layout,
        };
        library.Pipeline = Create(info, "a shader library");
    }

    VkPipeline VulkanPipelines::InputLibrary(const PipelineDescription& description)
    {
        // Keyed on the vertex input state alone.
        PipelineDescription key;
        key.PrimitiveTopology = description.PrimitiveTopology;
        key.AttributeCount = description.AttributeCount;
        key.BindingCount = description.BindingCount;
        std::copy_n(description.Attributes.begin(), description.AttributeCount, key.Attributes.begin());
        std::copy_n(description.Bindings.begin(), description.BindingCount, key.Bindings.begin());
        const auto [it, inserted] = inputLibraries.try_emplace(key);
        if (inserted)
        {
            Parts parts(key, settings, VK_NULL_HANDLE, VK_NULL_HANDLE);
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
            it->second = Create(info, "a vertex input library");
        }
        return it->second;
    }

    VkPipeline VulkanPipelines::OutputLibrary(const PipelineDescription& description)
    {
        // Keyed on the output state alone.
        PipelineDescription key;
        key.Blend = description.Blend;
        key.ColorFormat = description.ColorFormat;
        key.DepthFormat = description.DepthFormat;
        key.Samples = description.Samples;
        key.MaterialFormat = description.MaterialFormat;
        key.MaterialWriteMask = description.MaterialWriteMask;
        const auto [it, inserted] = outputLibraries.try_emplace(key);
        if (inserted)
        {
            Parts parts(key, settings, VK_NULL_HANDLE, VK_NULL_HANDLE);
            const VkGraphicsPipelineLibraryCreateInfoEXT part{
                .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT,
                .pNext = &parts.Rendering,
                .flags = VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_OUTPUT_INTERFACE_BIT_EXT,
            };
            const VkPipelineDynamicStateCreateInfo dynamic = Parts::Dynamic(Parts::OutputDynamic);
            const VkGraphicsPipelineCreateInfo info{
                .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                .pNext = &part,
                .flags = VK_PIPELINE_CREATE_LIBRARY_BIT_KHR,
                .pMultisampleState = &parts.Multisample,
                .pColorBlendState = &parts.ColorBlend,
                .pDynamicState = &dynamic,
            };
            it->second = Create(info, "an output library");
        }
        return it->second;
    }

    VkPipeline VulkanPipelines::Linked(const PipelineDescription& description)
    {
        if (!settings.Libraries)
        {
            return VK_NULL_HANDLE;
        }
        if (const auto it = linked.find(description); it != linked.end())
        {
            return it->second;
        }
        const auto vertex = libraries.find(description.VertexShader.Value);
        const auto fragment = libraries.find(description.FragmentShader.Value);
        if (vertex == libraries.end() || fragment == libraries.end())
        {
            return VK_NULL_HANDLE;
        }
        // Made ahead on the workers; only the first draws can find them unfinished.
        Finish(*vertex->second);
        Finish(*fragment->second);
        const std::array parts{ InputLibrary(description), vertex->second->Pipeline, fragment->second->Pipeline, OutputLibrary(description) };
        VkPipeline pipeline = VK_NULL_HANDLE;
        if (std::ranges::none_of(parts, [](VkPipeline library)
        {
            return library == VK_NULL_HANDLE;
        }))
        {
            const VkPipelineLibraryCreateInfoKHR linking{
                .sType = VK_STRUCTURE_TYPE_PIPELINE_LIBRARY_CREATE_INFO_KHR,
                .libraryCount = static_cast<std::uint32_t>(parts.size()),
                .pLibraries = parts.data(),
            };
            const VkGraphicsPipelineCreateInfo info{
                .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                .pNext = &linking,
                .layout = settings.Layout,
            };
            pipeline = Create(info, "a linked pipeline");
        }
        linked.emplace(description, pipeline);
        return pipeline;
    }

    void VulkanPipelines::LoadCache()
    {
        std::vector<char> data;
        if (!settings.Directory.empty())
        {
            data = ReadFile(settings.Directory / CacheFile);
        }
        // The driver checks that the data is its own, and starts empty where it is not.
        const VkPipelineCacheCreateInfo info{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO,
            .initialDataSize = data.size(),
            .pInitialData = data.empty() ? nullptr : data.data(),
        };
        if (vulkan.vkCreatePipelineCache(settings.Device, &info, nullptr, &cache) != VK_SUCCESS)
        {
            const VkPipelineCacheCreateInfo empty{ .sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO };
            vulkan.vkCreatePipelineCache(settings.Device, &empty, nullptr, &cache);
        }
    }

    void VulkanPipelines::SaveCache() const
    {
        if (!cache || settings.Directory.empty())
        {
            return;
        }
        std::size_t size = 0;
        if (vulkan.vkGetPipelineCacheData(settings.Device, cache, &size, nullptr) != VK_SUCCESS || size == 0)
        {
            return;
        }
        std::vector<char> data(size);
        if (vulkan.vkGetPipelineCacheData(settings.Device, cache, &size, data.data()) != VK_SUCCESS)
        {
            return;
        }
        ReplaceFile(settings.Directory / CacheFile, std::span(data).first(size));
    }

    void VulkanPipelines::LoadRecords()
    {
        if (settings.Directory.empty())
        {
            return;
        }
        const std::vector<char> data = ReadFile(settings.Directory / RecordFile);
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
            const auto samples = record.Description.Samples;
            if (!(samples & settings.SampleCounts) || (samples & (samples - 1)))
                continue;
            if (records.emplace(record, false).second)
            {
                waiting.emplace(record.VertexShader, record);
                waiting.emplace(record.FragmentShader, record);
            }
        }
    }

    void VulkanPipelines::SaveRecords() const
    {
        if (settings.Directory.empty())
        {
            return;
        }
        // Earlier records this run did not use are the first to go.
        std::vector<const Record*> kept;
        std::vector<const Record*> unused;
        for (const auto& [record, used] : records)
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
        ReplaceFile(settings.Directory / RecordFile, data);
    }
}
