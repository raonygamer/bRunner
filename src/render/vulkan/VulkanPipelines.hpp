#pragma once

#include "render/vulkan/VulkanLoader.hpp"
#include <brunner/render/DrawTypes.hpp>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <span>
#include <thread>
#include <unordered_map>
#include <vector>

namespace brunner::render
{
    // The Vulkan backend's pipelines, made when a draw first needs one, or ahead of it on
    // worker threads, and kept. The driver's pipeline cache is kept on disk, and so is a
    // record of each pipeline made, by its description and its shaders' contents: once a
    // later run has made both shaders of a record, its pipeline is made in the background,
    // so that the draws that need it find it ready instead of waiting for the driver.
    //
    // Where the device links pipelines from libraries quickly, draws that give fallback
    // shaders do not wait for their pipeline: it is made on the workers, and until it is,
    // they draw with a pipeline linked from libraries of the fallback shaders, made ahead
    // on the workers too, and of their vertex input and output state.
    //
    // Shaders are added and removed, and pipelines asked for, on the recording thread.
    class VulkanPipelines
    {
    public:
        struct Settings
        {
            VkDevice Device = VK_NULL_HANDLE;
            VkPipelineLayout Layout = VK_NULL_HANDLE;
            // The formats of a pass's color and depth targets.
            VkFormat ColorFormat = VK_FORMAT_UNDEFINED;
            VkFormat Depth16Format = VK_FORMAT_UNDEFINED;
            VkFormat Depth24Stencil8Format = VK_FORMAT_UNDEFINED;
            bool DepthClamp = false;
            // VK_EXT_graphics_pipeline_library, with fast linking.
            bool Libraries = false;
            // Where the cache and the records are kept; empty for neither.
            std::filesystem::path Directory;
        };

        VulkanPipelines(const VulkanLoader& vulkan, const Settings& settings);
        // Waits for the workers, then saves the cache and the records.
        ~VulkanPipelines();
        VulkanPipelines(const VulkanPipelines&) = delete;
        VulkanPipelines& operator=(const VulkanPipelines&) = delete;

        // A shader made from code, which recorded pipelines may now be made with.
        void addShader(ShaderHandle shader, VkShaderModule module, std::span<const std::uint32_t> code, ShaderStage stage);
        // Makes the library of a fallback shader on the workers.
        void prepareFallback(ShaderHandle shader);
        // Forgets a shader. Returns the pipelines made from it, which the caller destroys once
        // the GPU is done with them; no worker uses the shader's module any more.
        std::vector<VkPipeline> removeShader(ShaderHandle shader);
        // The pipeline for description; null where it cannot be made, which is kept so that
        // it is not tried again. With wait, it is made now unless a worker has; without, it
        // is left to the workers, first among their work, and is null until they have made
        // it.
        VkPipeline pipeline(const PipelineDescription& description, bool wait);
        // A pipeline for description, whose shaders are fallback shaders, linked now from
        // libraries; null without libraries.
        VkPipeline linked(const PipelineDescription& description);

        bool libraries() const noexcept
        {
            return m_Settings.Libraries;
        }

    private:
        enum class Progress : std::uint8_t
        {
            Queued,
            Making,
            Made
        };

        struct Entry
        {
            PipelineDescription Description;
            VkShaderModule VertexModule = VK_NULL_HANDLE;
            VkShaderModule FragmentModule = VK_NULL_HANDLE;
            VkPipeline Pipeline = VK_NULL_HANDLE;
            // Queued entries are taken by the first thread that moves them on.
            std::atomic<Progress> State = Progress::Queued;
        };

        // A pipeline made, with its shaders named by their contents.
        struct Record
        {
            PipelineDescription Description;
            std::uint64_t VertexShader = 0;
            std::uint64_t FragmentShader = 0;

            friend bool operator==(const Record&, const Record&) = default;
        };

        struct RecordHash
        {
            std::size_t operator()(const Record& record) const noexcept;
        };

        struct PipelineHash
        {
            std::size_t operator()(const PipelineDescription& description) const noexcept
            {
                return hashOf(description);
            }
        };

        struct Shader
        {
            VkShaderModule Module = VK_NULL_HANDLE;
            std::uint64_t Hash = 0;
            ShaderStage Stage = ShaderStage::Vertex;
        };

        // A fallback shader's library: its pre-rasterization or fragment shader state.
        struct Library
        {
            VkShaderModule Module = VK_NULL_HANDLE;
            ShaderStage Stage = ShaderStage::Vertex;
            VkPipeline Pipeline = VK_NULL_HANDLE;
            std::atomic<Progress> State = Progress::Queued;
        };

        // The workers' work: an entry or a library.
        struct Job
        {
            Entry* Pipeline = nullptr;
            Library* ShaderLibrary = nullptr;
        };

        struct Parts;

        VkPipeline create(const VkGraphicsPipelineCreateInfo& info, const char* what) const;
        // Makes entry's pipeline, or library's; any thread.
        void make(Entry& entry) const;
        void make(Library& library) const;
        // Makes entry's pipeline here, or waits for the worker making it.
        template <typename Work>
        void finish(Work& work) const;
        // The library of a description's vertex input state, or of its output state.
        VkPipeline inputLibrary(const PipelineDescription& description);
        VkPipeline outputLibrary(const PipelineDescription& description);
        // A new entry for description, null where its shaders are gone.
        Entry* addEntry(const PipelineDescription& description, Progress state);
        void work(std::stop_token stop);
        void loadRecords();
        void saveRecords() const;
        void loadCache();
        void saveCache() const;

        const VulkanLoader& m_Vulkan;
        Settings m_Settings;
        VkPipelineCache m_Cache = VK_NULL_HANDLE;
        std::unordered_map<PipelineDescription, std::unique_ptr<Entry>, PipelineHash> m_Entries;
        std::unordered_map<std::uint32_t, Shader> m_Shaders;
        // The last shader added with each content.
        std::unordered_map<std::uint64_t, ShaderHandle> m_ShadersByHash;

        // Records of this run and earlier ones, each marked when this run made its
        // pipeline, and the earlier ones still waiting for a shader, by each of their
        // shaders.
        std::unordered_map<Record, bool, RecordHash> m_Records;
        std::unordered_multimap<std::uint64_t, Record> m_Waiting;

        std::unordered_map<std::uint32_t, std::unique_ptr<Library>> m_Libraries;
        std::unordered_map<PipelineDescription, VkPipeline, PipelineHash> m_InputLibraries;
        std::unordered_map<PipelineDescription, VkPipeline, PipelineHash> m_OutputLibraries;
        std::unordered_map<PipelineDescription, VkPipeline, PipelineHash> m_Linked;

        std::mutex m_QueueMutex;
        std::condition_variable_any m_QueueChanged;
        std::deque<Job> m_Queue;
        // Last, so that the workers stop before the rest goes.
        std::vector<std::jthread> m_Workers;
    };
}
