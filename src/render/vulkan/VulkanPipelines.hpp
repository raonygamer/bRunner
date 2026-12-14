#pragma once

#include "render/vulkan/VulkanLoader.hpp"
#include <runner/render/DrawTypes.hpp>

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

namespace runner::render
{
    /// Owns Vulkan pipelines, compiling them on demand or ahead of draws on worker threads.
    ///
    /// The driver cache and a record of pipeline descriptions keyed by shader contents survive across runs.
    /// Registering both shaders of a saved record schedules its pipeline for background compilation.
    ///
    /// On devices with fast linking, draws supplying fallback shaders can use a linked pipeline while a worker
    /// builds the specialized one. Workers prepare the shader libraries in advance. Vertex input and fragment
    /// output libraries are cached separately.
    ///
    /// @note Add and remove shaders and request pipelines on the backend recording thread. The loader, device and
    ///       pipeline layout must remain valid until all workers stop and the pipelines have been destroyed.
    class VulkanPipelines
    {
    public:
        /// Device resources and capabilities fixed for the compiler's lifetime.
        struct Settings
        {
            VkDevice Device = VK_NULL_HANDLE; ///< Logical device used to create and destroy pipelines.
            /// Shared descriptor layout for complete pipelines and shader libraries.
            VkPipelineLayout Layout = VK_NULL_HANDLE;
            VkFormat ColorFormat = VK_FORMAT_UNDEFINED;   ///< Device format for BGRA8 attachments.
            VkFormat Depth16Format = VK_FORMAT_UNDEFINED; ///< Device format for depth-only attachments.
            /// Selected device format for combined depth and stencil.
            VkFormat Depth24Stencil8Format = VK_FORMAT_UNDEFINED;
            std::uint32_t SampleCounts = 1;  ///< Raster counts eligible for warmup on the current device.
            bool DepthClamp = false;         ///< Whether rasterization may clamp depth outside the clip range.
            bool Libraries = false;          ///< Whether VK_EXT_graphics_pipeline_library with fast linking is available.
            std::filesystem::path Directory; ///< Folder for the driver cache and records, empty to disable disk storage.
        };

        /// Loads earlier cache data and starts compiler workers.
        ///
        /// @param loader Vulkan dispatch table borrowed by all compiler threads.
        /// @param deviceSettings Device configuration copied for worker use.
        VulkanPipelines(const VulkanLoader& loader, const Settings& deviceSettings);
        /// Stops and joins workers, releases compiled pipelines and saves the driver cache and records.
        ///
        /// @note Wait for the device to finish using these pipelines before destroying the compiler.
        ~VulkanPipelines();
        /// Prevents duplicating ownership of pipelines and worker jobs.
        VulkanPipelines(const VulkanPipelines&) = delete;
        /// Keeps pending work associated with its original device and caches.
        VulkanPipelines& operator=(const VulkanPipelines&) = delete;

        /// Registers a module and schedules saved pipelines whose two shader contents are now available.
        ///
        /// @param shader New renderer handle for the module.
        /// @param module Live device module to use during compilation.
        /// @param code SPIR-V words from which the module was created.
        /// @param stage Stage of the supplied module.
        /// @note Keep the module live through RemoveShader() or compiler destruction. The code bytes are read
        ///       only during this call.
        void AddShader(ShaderHandle shader, VkShaderModule module, std::span<const std::uint32_t> code, ShaderStage stage);
        /// Prioritizes a fallback shader library for background creation when fast linking is enabled.
        ///
        /// Missing shaders and already scheduled libraries are ignored.
        ///
        /// @param shader Registered shader to compile into a library.
        void PrepareFallback(ShaderHandle shader);
        /// Cancels queued uses and waits for active compilation to stop using the shader.
        ///
        /// @param shader Handle to unregister.
        /// @return Specialized pipelines, linked pipelines and shader library to retire, empty if the shader is
        ///         unknown.
        /// @note The caller acquires ownership of the returned pipelines and must wait for GPU completion before
        ///       destroying them.
        std::vector<VkPipeline> RemoveShader(ShaderHandle shader);
        /// Requests a specialized pipeline and caches the result, including a failed creation.
        ///
        /// A new asynchronous request goes ahead of speculative work from older records.
        ///
        /// @param description Shader handles and fixed pipeline state.
        /// @param wait True to finish compilation before returning, false to let a worker compile.
        /// @return Borrowed pipeline or VK_NULL_HANDLE for missing shaders, creation failure or unfinished
        ///         asynchronous work.
        VkPipeline Pipeline(const PipelineDescription& description, bool wait);
        /// Combines input, fallback shader and output libraries, waiting for shader libraries when necessary.
        ///
        /// @param description Pipeline state with two previously prepared fallback shader handles.
        /// @return Borrowed linked pipeline or VK_NULL_HANDLE if linking is unavailable, a library is absent or
        ///         creation failed.
        VkPipeline Linked(const PipelineDescription& description);

        /// Checks whether draws can link a fallback while a specialized pipeline builds.
        ///
        /// @return True when fast graphics pipeline library linking is enabled.
        bool HasLibraries() const noexcept
        {
            return settings.Libraries;
        }

    private:
        /// Claim and completion state shared by the drawing and compiler threads.
        enum class Progress : std::uint8_t
        {
            Queued, ///< Waiting for a worker or a synchronous request to claim the work.
            Making, ///< Claimed by exactly one thread, with the result still pending.
            Made    ///< No further work remains, including after failure or cancellation.
        };

        /// Stable storage for a specialized pipeline job and its published result.
        struct Entry
        {
            PipelineDescription Description; ///< Cache key with live shader handles.
            /// Vertex module borrowed until the job is finished or cancelled.
            VkShaderModule VertexModule = VK_NULL_HANDLE;
            /// Fragment module borrowed until the job is finished or cancelled.
            VkShaderModule FragmentModule = VK_NULL_HANDLE;
            VkPipeline Pipeline = VK_NULL_HANDLE;           ///< Published pipeline, null before completion or after failure.
            std::atomic<Progress> State = Progress::Queued; ///< First thread to claim Queued performs the compilation.
        };

        /// Pipeline saved across runs with shader contents identifying its stages.
        struct Record
        {
            PipelineDescription Description;  ///< Pipeline state with process-local shader handles cleared.
            std::uint64_t VertexShader = 0;   ///< Content hash of the vertex module.
            std::uint64_t FragmentShader = 0; ///< Content hash of the fragment module.

            /// Compares persistent pipeline identities.
            ///
            /// @return True when the state and both shader hashes match.
            friend bool operator==(const Record&, const Record&) = default;
        };

        /// Indexes saved descriptions independently of runtime shader handles.
        struct RecordHash
        {
            /// Mixes pipeline state with both shader content hashes.
            ///
            /// @param record Saved pipeline identity.
            /// @return Hash for the persistent record table.
            std::size_t operator()(const Record& record) const noexcept;
        };

        /// Indexes live pipelines by the renderer's portable description.
        struct PipelineHash
        {
            /// Hashes the active fields of a live pipeline description.
            ///
            /// @param description Pipeline state to index.
            /// @return Cache hash compatible with PipelineDescription equality.
            std::size_t operator()(const PipelineDescription& description) const noexcept
            {
                return HashOf(description);
            }
        };

        /// Live module and metadata for matching a saved shader reference.
        struct Shader
        {
            VkShaderModule Module = VK_NULL_HANDLE;  ///< Device module borrowed from VulkanRenderer.
            std::uint64_t Hash = 0;                  ///< Content hash used to match records from other runs.
            ShaderStage Stage = ShaderStage::Vertex; ///< Pipeline stage used when preparing a fallback library.
        };

        /// Fallback pre-rasterization or fragment shader library compiled independently of vertex input and
        /// output.
        struct Library
        {
            VkShaderModule Module = VK_NULL_HANDLE;  ///< Module providing this library's single shader.
            ShaderStage Stage = ShaderStage::Vertex; ///< Stage selecting the graphics library subset.
            VkPipeline Pipeline = VK_NULL_HANDLE;    ///< Compiled library handle, null before completion or after failure.
            /// Atomic claim and completion state for the compiler and first draw.
            std::atomic<Progress> State = Progress::Queued;
        };

        /// Borrowed reference to one queued pipeline or shader library.
        ///
        /// @note Exactly one pointer is set. RemoveShader() removes queued references before freeing the
        ///       associated work.
        struct Job
        {
            Entry* Pipeline = nullptr;        ///< Specialized pipeline work, null for a library job.
            Library* ShaderLibrary = nullptr; ///< Fallback shader work, null for a complete pipeline.
        };

        /// Storage for native creation records that point to one another during a driver call.
        struct Parts;

        /// Asks the driver to compile or link one pipeline using the shared cache.
        ///
        /// @param info Vulkan pipeline description with all referenced state valid for this call.
        /// @param what Kind of pipeline or library to identify in diagnostics.
        /// @return New pipeline handle or VK_NULL_HANDLE after logging the failure.
        VkPipeline Create(const VkGraphicsPipelineCreateInfo& info, const char* what) const;
        /// Builds a complete pipeline and stores the result for publication by the claiming thread.
        ///
        /// @param entry Claimed specialized pipeline job.
        /// @note The caller must own the Making state for this entry.
        void Make(Entry& entry) const;
        /// Builds one shader library and stores its result for publication.
        ///
        /// @param library Claimed fallback shader job.
        /// @note The caller must own the Making state for this library.
        void Make(Library& library) const;
        /// Compiles an unclaimed job here or waits for the claiming thread to publish its result.
        ///
        /// @tparam WorkItem Entry or Library carrying atomic progress and a pipeline result.
        /// @param work Job needed synchronously by a draw.
        template <typename WorkItem>
        void Finish(WorkItem& work) const;
        /// Reuses or creates a vertex input library keyed by topology, attributes and bindings.
        ///
        /// @param description Source of the vertex input and assembly state.
        /// @return Cached vertex input library or VK_NULL_HANDLE if creation failed.
        VkPipeline InputLibrary(const PipelineDescription& description);
        /// Reuses or creates an output library keyed by blending and attachment formats.
        ///
        /// @param description Source of the blend and attachment state.
        /// @return Cached fragment output library or VK_NULL_HANDLE if creation failed.
        VkPipeline OutputLibrary(const PipelineDescription& description);
        /// Registers an uncached description with both live shader modules.
        ///
        /// @param description New cache key with both shader handles.
        /// @param state Initial claim status, Queued for a worker or Making for immediate compilation.
        /// @return Pointer owned by the entry table, or null if either module is missing.
        Entry* AddEntry(const PipelineDescription& description, Progress state);
        /// Claims queued jobs under the queue lock, compiles outside it and signals completion.
        ///
        /// @param stop Wakes an idle worker and permits shutdown.
        void RunWorker(std::stop_token stop);
        /// Indexes saved descriptions under both shader hashes, ignoring incompatible headers and trailing
        /// partial records.
        void LoadRecords();
        /// Persists this run's records and retains unused earlier records up to the remaining limit.
        void SaveRecords() const;
        /// Creates the driver pipeline cache from disk, retrying with empty data if necessary.
        void LoadCache();
        /// Replaces the disk cache when storage is enabled and the driver supplies a nonempty blob.
        void SaveCache() const;

        const VulkanLoader& vulkan;             ///< Borrowed dispatch table used by the recording and compiler threads.
        Settings settings;                      ///< Immutable copy of the device configuration for each compilation.
        VkPipelineCache cache = VK_NULL_HANDLE; ///< Shared driver cache, null if even empty cache creation failed.
        /// Stable pipeline jobs and results indexed by live description.
        std::unordered_map<PipelineDescription, std::unique_ptr<Entry>, PipelineHash> entries;
        /// Registered modules indexed by renderer shader identifier.
        std::unordered_map<std::uint32_t, Shader> shaders;
        /// Most recently registered handle for each shader content hash.
        std::unordered_map<std::uint64_t, ShaderHandle> shadersByHash;

        /// Persistent records with a flag for descriptions requested or matched this run.
        std::unordered_map<Record, bool, RecordHash> records;
        /// Earlier records indexed by both stage hashes until both modules are available.
        std::unordered_multimap<std::uint64_t, Record> waiting;

        /// Fallback shader library jobs indexed by shader handle.
        std::unordered_map<std::uint32_t, std::unique_ptr<Library>> libraries;
        /// Cached vertex input libraries keyed only by input state.
        std::unordered_map<PipelineDescription, VkPipeline, PipelineHash> inputLibraries;
        /// Cached fragment output libraries keyed only by output state.
        std::unordered_map<PipelineDescription, VkPipeline, PipelineHash> outputLibraries;
        /// Completed fallback links, including null results for failed attempts.
        std::unordered_map<PipelineDescription, VkPipeline, PipelineHash> linked;

        std::mutex queueMutex;                    ///< Protects job insertion, withdrawal and worker claims against shader removal.
        std::condition_variable_any queueChanged; ///< Wakes waiting workers for new requests or shutdown.
        std::deque<Job> queue;                    ///< Pending jobs with immediate draw requests ahead of saved records.
        /// Compiler threads declared last so they stop before the state they use disappears.
        std::vector<std::jthread> workers;
    };
}
