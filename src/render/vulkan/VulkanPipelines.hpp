#pragma once

#include "render/DrawTypes.hpp"
#include "render/vulkan/VulkanLoader.hpp"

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

namespace blackout::render
{
    inline VkCompareOp vulkanCompare(CompareOperation operation)
    {
        // The enumerations share their order.
        return static_cast<VkCompareOp>(operation);
    }

    // The Vulkan backend's pipelines, made when a draw first needs one, or ahead of it on
    // worker threads, and kept. The driver's pipeline cache is kept on disk, and so is a
    // record of each pipeline made, by its description and its shaders' contents: once a
    // later run has made both shaders of a record, its pipeline is made in the background,
    // so that the draws that need it find it ready instead of waiting for the driver.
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
            // Where the cache and the records are kept; empty for neither.
            std::filesystem::path Directory;
        };

        VulkanPipelines(const VulkanLoader& vulkan, const Settings& settings);
        // Waits for the workers, then saves the cache and the records.
        ~VulkanPipelines();
        VulkanPipelines(const VulkanPipelines&) = delete;
        VulkanPipelines& operator=(const VulkanPipelines&) = delete;

        // A shader made from code, which recorded pipelines may now be made with.
        void addShader(ShaderHandle shader, VkShaderModule module, std::span<const std::uint32_t> code);
        // Forgets a shader. Returns the pipelines made from it, which the caller destroys once
        // the GPU is done with them; no worker uses the shader's module any more.
        std::vector<VkPipeline> removeShader(ShaderHandle shader);
        // Whether a fragment shader writes its fragments' depth. Its pipelines fix the depth
        // test, write and comparison rather than taking them as dynamic state: RADV in Mesa
        // 26.3 crashes drawing with a pipeline that takes a dynamic depth test enable and
        // whose fragment shader writes depth.
        bool replacesDepth(ShaderHandle fragmentShader) const;
        // The pipeline for description, made now unless a worker has; null where it cannot be
        // made, which is kept so that it is not tried again. state gives the depth state a
        // pipeline whose fragment shader replaces depth fixes.
        VkPipeline pipeline(const PipelineDescription& description, const DrawState& state);

    private:
        enum class Progress : std::uint8_t
        {
            Queued,
            Making,
            Made
        };

        // The depth state a pipeline fixes, all false for one that takes it dynamically.
        struct FixedDepth
        {
            bool Fixed = false;
            bool Test = false;
            bool Write = false;
            CompareOperation Compare = CompareOperation::Always;

            friend bool operator==(const FixedDepth&, const FixedDepth&) = default;
        };

        struct EntryKey
        {
            PipelineDescription Description;
            FixedDepth Depth;

            friend bool operator==(const EntryKey&, const EntryKey&) = default;
        };

        struct Entry
        {
            PipelineDescription Description;
            FixedDepth Depth;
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

        struct EntryHash
        {
            std::size_t operator()(const EntryKey& key) const noexcept
            {
                return hashOf(key.Description) ^ (key.Depth.Fixed ? 0x9E3779B97F4A7C15ull * (1u + key.Depth.Test + 2u * key.Depth.Write + 4u * static_cast<std::uint32_t>(key.Depth.Compare)) : 0);
            }
        };

        struct Shader
        {
            VkShaderModule Module = VK_NULL_HANDLE;
            std::uint64_t Hash = 0;
            bool ReplacesDepth = false;
        };

        // Makes entry's pipeline; any thread.
        void make(Entry& entry) const;
        // Makes entry's pipeline here, or waits for the worker making it.
        void finish(Entry& entry) const;
        // A new entry for key, null where its shaders are gone.
        Entry* addEntry(const EntryKey& key, Progress state);
        void work(std::stop_token stop);
        void loadRecords();
        void saveRecords() const;
        void loadCache();
        void saveCache() const;

        const VulkanLoader& m_Vulkan;
        Settings m_Settings;
        VkPipelineCache m_Cache = VK_NULL_HANDLE;
        std::unordered_map<EntryKey, std::unique_ptr<Entry>, EntryHash> m_Entries;
        std::unordered_map<std::uint32_t, Shader> m_Shaders;
        // The last shader added with each content.
        std::unordered_map<std::uint64_t, ShaderHandle> m_ShadersByHash;

        // Records of this run and earlier ones, each marked when this run made its
        // pipeline, and the earlier ones still waiting for a shader, by each of their
        // shaders.
        std::unordered_map<Record, bool, RecordHash> m_Records;
        std::unordered_multimap<std::uint64_t, Record> m_Waiting;

        std::mutex m_QueueMutex;
        std::condition_variable_any m_QueueChanged;
        std::deque<Entry*> m_Queue;
        // Last, so that the workers stop before the rest goes.
        std::vector<std::jthread> m_Workers;
    };
}
