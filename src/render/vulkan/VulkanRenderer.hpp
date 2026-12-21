#pragma once

#include "render/vulkan/SwapchainSurface.hpp"
#include "render/vulkan/VulkanLoader.hpp"
#include "render/vulkan/VulkanPipelines.hpp"
#include <runner/platform/Window.hpp>
#include <runner/render/Backend.hpp>
#include <runner/render/vulkan/Pass.hpp>
#include <runner/render/vulkan/Presentation.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace runner::render
{
    /// Records draws and uploads on a Vulkan 1.1 device using dynamic rendering, synchronization2, timeline
    /// semaphores and extended dynamic state.
    ///
    /// Each frame slot owns mapped streaming storage, a graphics command buffer and an optional upload buffer
    /// submitted first. A resource already read in the frame is updated in draw order. VulkanPipelines prepares
    /// known pipelines in advance and each draw sets dynamic state.
    ///
    /// With a presentation surface the backend fits the title's image into the window. Without a usable surface
    /// it continues rendering offscreen.
    class VulkanRenderer final : public Backend
    {
    public:
        /// Maximum number of submitted frames before a slot must be reused.
        static constexpr std::uint32_t FramesInFlight = 2;

        /// A slot's frame timestamps, in the order of its query pool entries.
        enum Timestamp : std::uint32_t
        {
            UploadStart,   ///< Head of the upload commands, submitted before the frame's drawing.
            FrameStart,    ///< Head of the frame's first drawing commands.
            FrameEnd,      ///< Tail of the frame's last commands.
            TimestampCount ///< Entries per slot.
        };

        /// Loads Vulkan and initializes the renderer, using offscreen rendering when presentation is unavailable.
        ///
        /// @param window Destination window, or null for offscreen rendering.
        /// @param paced True for synchronized presentation, false to prefer immediate or mailbox modes.
        /// @param failure Receives the initialization diagnostic on failure.
        /// @return Initialized backend or null with a diagnostic in @p failure if Vulkan setup fails.
        /// @note The supplied window must outlive the renderer.
        static std::unique_ptr<VulkanRenderer> Create(platform::Window* window, bool paced, std::string& failure);

        /// Checks for a presentation surface.
        ///
        /// @return True while a Vulkan surface exists, even if the window is minimized.
        bool Presents() const noexcept
        {
            return surface != VK_NULL_HANDLE;
        }

        /// Waits for the device to idle, stops compilation and releases pending and live resources before
        /// unloading Vulkan.
        ~VulkanRenderer() override;

        /// Exposes limits and features selected during device setup.
        ///
        /// @return Renderer-owned device capabilities, valid for the lifetime of this backend.
        const Capabilities& GetCapabilities() const noexcept override
        {
            return capabilities;
        }

        /// Allocates a sampleable attachment with transfer support, leaving the handle unknown on failure.
        ///
        /// @param target New identifier assigned by the renderer.
        /// @param description Target size, pixel format and title identity.
        void CreateTarget(TargetHandle target, const TargetDescription& description) override;
        /// Retires an attachment and any copy made for sampling, deferring release until GPU completion.
        ///
        /// @param target Attachment to remove, ignored if unknown.
        void DestroyTarget(TargetHandle target) override;
        /// Creates a module and registers its contents for pipeline compilation. Empty or rejected modules leave
        /// the handle unregistered.
        ///
        /// @param shader New shader identifier.
        /// @param stage Stage that executes the module.
        /// @param module SPIR-V words borrowed for this call.
        void CreateShader(ShaderHandle shader, ShaderStage stage, std::span<const std::uint32_t> module) override;
        /// Stops compilation using the module and defers release of the module and dependent pipelines.
        ///
        /// @param shader Shader to unregister, ignored if unknown.
        void DestroyShader(ShaderHandle shader) override;
        /// Schedules a general shader library for early compilation where fast linking is supported.
        ///
        /// @param shader Previously registered fallback shader.
        void PrepareFallback(ShaderHandle shader) override;
        /// Creates an image and sampling view, leaving unsupported or failed allocations unregistered.
        ///
        /// @param texture New texture identifier.
        /// @param description Shape, level count, colour format and title identity.
        void CreateTexture(TextureHandle texture, const TextureDescription& description) override;
        /// Stages one complete subresource and orders the transfer after earlier reads. Invalid levels, faces and
        /// insufficient or misaligned rows are ignored.
        ///
        /// @param texture Registered destination texture.
        /// @param level Zero-based mip level.
        /// @param face Cube layer from zero to five, zero otherwise.
        /// @param texels Source data for every slice at this level, borrowed during this call.
        /// @param rowPitch Byte distance between successive rows of texels or compressed blocks.
        void UpdateTexture(TextureHandle texture, std::uint32_t level, std::uint32_t face, std::span<const std::byte> texels, std::uint32_t rowPitch) override;
        /// Removes a texture from future draws and defers release of its image and allocation.
        ///
        /// @param texture Image to retire, ignored if unknown.
        void DestroyTexture(TextureHandle texture) override;
        /// Allocates storage for persistent vertex data, preferring device-local memory.
        ///
        /// @param buffer New vertex buffer identifier.
        /// @param size Capacity in bytes. Zero leaves the handle unregistered.
        void CreateBuffer(BufferHandle buffer, std::size_t size) override;
        /// Stages new vertex bytes between earlier and later reads of the range. Empty or out-of-bounds updates
        /// are ignored.
        ///
        /// @param buffer Registered destination buffer.
        /// @param offset First destination byte.
        /// @param bytes Replacement data borrowed for this call.
        void UpdateBuffer(BufferHandle buffer, std::size_t offset, std::span<const std::byte> bytes) override;
        /// Removes a buffer from future draws and defers release until pending accesses finish.
        ///
        /// @param buffer Buffer to retire, ignored if unknown.
        void DestroyBuffer(BufferHandle buffer) override;

        /// Opens the frame slot unless a resource upload has already opened it.
        ///
        /// @param frame Frame being recorded, identified internally by the backend frame counter.
        void BeginFrame(const FrameInfo& frame) override;
        /// Saves the attachment selection and begins dynamic rendering in the current frame.
        ///
        /// @param pass Frame and pass identity, attachment handles and drawing extent.
        void BeginPass(const PassInfo& pass) override;
        /// Clears available attachment aspects after intersecting the clear region with the pass area.
        ///
        /// @param pass Active pass and its dimensions.
        /// @param values Requested aspects, clear values and region in target pixels.
        void Clear(const PassInfo& pass, const ClearValues& values) override;
        /// Records a draw with its specialized pipeline or a linked fallback while compilation proceeds.
        ///
        /// When the draw samples its own attachment, it reads a snapshot from before the draw. Missing or
        /// incompatible textures use transparent images. An empty viewport or unavailable pipeline skips the
        /// draw.
        ///
        /// @param pass Active pass used to identify attachment reads.
        /// @param call Pipeline, dynamic state and resources borrowed for this call.
        void Draw(const PassInfo& pass, const DrawCall& call) override;
        /// Ends dynamic rendering and releases the saved attachment selection.
        ///
        /// @param pass Pass being closed, already tracked by the backend.
        void EndPass(const PassInfo& pass) override;
        /// Submits pending transfers and draws, advancing the completion timeline even for offscreen frames.
        ///
        /// When a frame should be displayed, the backend tries to restore a lost surface and acquire a swapchain
        /// image. Unavailable images leave the previous frame visible.
        ///
        /// @param present Source image and display choices for the completed frame.
        void Present(const PresentInfo& present) override;

    private:
        friend class vulkan::Pass;
        friend class vulkan::Presentation;

        /// @param observer Observer about to be removed.
        void ReleaseObserver(PassObserver& observer) override;
        /// @return Queue families and counts to request at device creation.
        std::vector<VkDeviceQueueCreateInfo> PlanQueues();
        /// Submit open command buffers, optionally presenting a previously acquired image.
        /// @param imageIndex Swapchain image or empty for offscreen submissions.
        void SubmitFrame(std::optional<std::uint32_t> imageIndex);
        /// Waits for presentation workers to stop submitting before waiting on the device.
        void WaitForPresentation();

        /// A single allocation used for rasterization or as a resolved title image.
        struct Attachment
        {
            VkImage Image = VK_NULL_HANDLE;    ///< Device image usable for attachment, sampling and transfer.
            VkImageView View = VK_NULL_HANDLE; ///< Attachment view spanning all aspects of the format.
            /// Depth-only view for a combined depth and stencil image, otherwise the attachment view.
            VkImageView SampleView = VK_NULL_HANDLE;
            VkImageView StencilView = VK_NULL_HANDLE;         ///< Lazily requested stencil-only view.
            VkDeviceMemory Memory = VK_NULL_HANDLE;           ///< Allocation bound to the attachment image.
            VkImageLayout Layout = VK_IMAGE_LAYOUT_UNDEFINED; ///< Layout reached by the most recent recorded transition.
        };

        /// A sampleable target and its optional persistent multisample storage.
        struct Target : Attachment
        {
            TargetDescription Description; ///< Extent and format common to both images.
            Attachment Raster;             ///< Retained across LOAD operations and feedback reads.
            std::uint64_t CopyFrame = 0;   ///< Frame containing the latest feedback group.
            std::uint32_t CopyPass = 0;    ///< Pass containing that group.
            std::uint8_t Group = 0;        ///< Zero when the next feedback read needs fresh pixels.
            TargetHandle Copy;             ///< Lazily allocated matching target sampled when the draw reads its own attachment.
        };

        /// Uploaded image kept in shader-read layout between transfers.
        struct Texture
        {
            /// Shape and storage used to validate uploads and match the shader's sampler type.
            TextureDescription Description;
            VkImage Image = VK_NULL_HANDLE;         ///< Sampled image with transfer destination usage.
            VkImageView View = VK_NULL_HANDLE;      ///< View of all mip levels and faces for shader access.
            VkDeviceMemory Memory = VK_NULL_HANDLE; ///< Allocation bound to the sampled image.
            /// Last frame that sampled this texture, initially all bits set.
            ///
            /// Further uploads in that frame must follow the recorded reads.
            std::uint64_t SampledFrame = ~std::uint64_t{ 0 };
        };

        /// Persistent vertex buffer with update ordering tracked by frame.
        struct Buffer
        {
            VkBuffer Handle = VK_NULL_HANDLE;       ///< Native vertex and transfer destination buffer.
            VkDeviceMemory Memory = VK_NULL_HANDLE; ///< Allocation backing the vertex data.
            VkDeviceSize Size = 0;                  ///< Byte capacity for validating uploads and vertex offsets.
            /// Last frame that read this buffer, initially all bits set, for ordering later updates.
            std::uint64_t ReadFrame = ~std::uint64_t{ 0 };
        };

        /// Reusable mapped buffer for one frame slot's transient data.
        struct StreamBlock
        {
            /// Buffer used for indices, vertices, uniform blocks and transfer sources.
            VkBuffer Buffer = VK_NULL_HANDLE;
            VkDeviceMemory Memory = VK_NULL_HANDLE; ///< Host-visible coherent allocation, preferably device-local.
            std::byte* Mapped = nullptr;            ///< CPU address kept mapped throughout the block's lifetime.
            VkDeviceSize Size = 0;                  ///< Total capacity in bytes.
        };

        /// Aligned region of a frame slot's streaming storage.
        ///
        /// @note Write through Pointer before submission. The area can be reused when the slot is reset after GPU
        ///       completion.
        struct StreamAllocation
        {
            VkBuffer Buffer = VK_NULL_HANDLE; ///< Backing buffer, null on allocation failure.
            VkDeviceSize Offset = 0;          ///< Byte offset within the buffer used for binding or transfer.
            std::byte* Pointer = nullptr;     ///< Writable address of the first reserved byte.
        };

        /// Image and sampler bindings that let draws share a texture set or omit a repeat push.
        struct DescriptorKey
        {
            /// Image views in texture binding order.
            std::array<VkImageView, binding::TextureSlots> Views{};
            /// Samplers paired with the image views.
            std::array<VkSampler, binding::TextureSlots> Samplers{};

            /// Compares texture bindings for descriptor reuse.
            ///
            /// @return True if every view and sampler matches.
            friend bool operator==(const DescriptorKey&, const DescriptorKey&) = default;
        };

        /// Combined image sampler descriptors for one texture set or push.
        ///
        /// @note Once populated, Write points into Images. Keep this object at the same address through the
        ///       Vulkan call.
        struct DescriptorWrites
        {
            /// Slot data in consecutive binding order.
            std::array<VkDescriptorImageInfo, binding::TextureSlots> Images{};
            VkWriteDescriptorSet Write{}; ///< Single descriptor write spanning the slot array.
        };

        /// Indexes per-frame texture sets by their complete bindings.
        struct DescriptorKeyHash
        {
            /// Combines the view and sampler handles of every slot.
            ///
            /// @param key Texture bindings of the draw.
            /// @return Texture set cache hash.
            std::size_t operator()(const DescriptorKey& key) const noexcept;
        };

        /// Buffer and range pairs for a reusable dynamic uniform set.
        ///
        /// Each draw supplies offsets at bind time so different allocations in the same buffers can share a set.
        struct UniformKey
        {
            VkBuffer VertexUniforms = VK_NULL_HANDLE;   ///< Stream buffer holding vertex constants.
            VkBuffer FragmentUniforms = VK_NULL_HANDLE; ///< Stream buffer holding fragment constants.
            VkDeviceSize VertexRange = 0;               ///< Byte range visible to the vertex shader.
            VkDeviceSize FragmentRange = 0;             ///< Byte range visible to the fragment shader.

            /// Compares uniform descriptors independently of dynamic offsets.
            ///
            /// @return True if both buffers and both byte ranges match.
            friend bool operator==(const UniformKey&, const UniformKey&) = default;
        };

        /// Indexes dynamic uniform sets within a frame slot.
        struct UniformKeyHash
        {
            /// Combines uniform buffer handles and ranges.
            ///
            /// @param key Uniform descriptors without per-draw offsets.
            /// @return Uniform set cache hash.
            std::size_t operator()(const UniformKey& key) const noexcept;
        };

        /// Indexes reusable samplers by their sampling behaviour.
        struct SamplerHash
        {
            /// Packs filtering, addressing, border colour and level bias bits into the cache hash.
            ///
            /// @param description Sampler state used by the draw.
            /// @return Sampler cache hash.
            std::size_t operator()(const SamplerDescription& description) const noexcept;
        };

        /// Most recent uniform allocation for one shader stage, retained for consecutive draws.
        struct StreamedUniforms
        {
            std::uint64_t Version = 0;        ///< Reusable content identifier, zero when reuse is disabled.
            VkBuffer Buffer = VK_NULL_HANDLE; ///< Stream buffer containing this block.
            VkDeviceSize Offset = 0;          ///< Aligned dynamic offset of the block in bytes.
            VkDeviceSize Size = 0;            ///< Descriptor range in bytes, including fallback data and padding.
        };

        /// Recording state and storage recycled together once a submission completes.
        struct FrameSlot
        {
            VkCommandPool Pool = VK_NULL_HANDLE; ///< Command pool reset when reusing this slot.
            /// Main drawing and presentation commands, including uploads after a read.
            VkCommandBuffer Commands = VK_NULL_HANDLE;
            VkCommandBuffer Uploads = VK_NULL_HANDLE;   ///< Transfer commands submitted before the main command buffer.
            VkCommandBuffer Before = VK_NULL_HANDLE;    ///< Drawing before the first dependency on independent compute.
            VkCommandPool ComputePool = VK_NULL_HANDLE; ///< Independent compute commands recycled with the drawing slot.
            VkCommandBuffer Compute = VK_NULL_HANDLE;   ///< Allocated on the first parallel dispatch.
            VkSemaphore Computed = VK_NULL_HANDLE;      ///< Signalled once for all asynchronous work in this slot.
            VkPipelineStageFlags2 Consumers = 0;        ///< First drawing stages that depend on asynchronous work.
            bool UploadsBegun = false;                  ///< Whether the upload buffer needs to be ended and submitted.
            /// Timeline value signalled by this slot's last submission, zero before first use.
            std::uint64_t Completion = 0;
            /// Timestamps the slot's last submission wrote, by the Timestamp bit for each.
            std::uint32_t Timestamps = 0;
            /// Semaphore signalled on acquisition of this frame's swapchain image.
            VkSemaphore Acquired = VK_NULL_HANDLE;
            std::vector<StreamBlock> Stream;               ///< Mapped blocks retained for the next use of this slot.
            std::size_t StreamBlockIndex = 0;              ///< Current block for transient allocations.
            VkDeviceSize StreamUsed = 0;                   ///< First unreserved byte in the active block, before alignment.
            std::vector<VkDescriptorPool> DescriptorPools; ///< Pools reset and reused after the slot completes.
            std::size_t DescriptorPoolIndex = 0;           ///< First pool to try for the next set allocation.
            /// Per-frame texture sets for devices using pooled descriptors.
            std::unordered_map<DescriptorKey, VkDescriptorSet, DescriptorKeyHash> DescriptorSets;
            /// Per-frame dynamic uniform sets shared across offsets.
            std::unordered_map<UniformKey, VkDescriptorSet, UniformKeyHash> UniformSets;
        };

        /// Presentation image and the completion signal reused with that image.
        struct SwapchainImage
        {
            VkImage Image = VK_NULL_HANDLE; ///< Image borrowed from the swapchain.
            /// Semaphore signalled when graphics work on this image is ready for presentation.
            VkSemaphore Rendered = VK_NULL_HANDLE;
        };

        /// Destruction scheduled after every recorded use has finished on the GPU.
        struct Deferred
        {
            std::uint64_t Completion;      ///< Earliest completed timeline value that permits destruction.
            std::function<void()> Destroy; ///< Action retaining the handles to destroy.
        };

        /// Takes ownership of the dispatch table and remembers the presentation request before initialization.
        ///
        /// @param loader Open system loader with global functions resolved.
        /// @param hostWindow Optional window borrowed for the renderer's lifetime.
        /// @param pacing Initial vertical synchronization preference.
        VulkanRenderer(std::unique_ptr<VulkanLoader> loader, platform::Window* hostWindow, bool pacing);

        /// Sets up the instance, device, frame slots and draw resources.
        ///
        /// @param failure Receives the initialization diagnostic on failure.
        /// @return True if all mandatory resources were created.
        bool Initialize(std::string& failure);
        /// Creates the Vulkan instance with optional validation, window surface and colour space support.
        ///
        /// @param failure Receives the initialization diagnostic on failure.
        /// @return False for an old loader, instance creation failure or missing required functions.
        bool CreateInstance(std::string& failure);
        /// Chooses a qualifying graphics queue and device, preferring presentation support over device class.
        ///
        /// @param failure Receives the initialization diagnostic on failure.
        /// @return False if no suitable queue exists or the chosen device lacks a sampled depth-stencil format.
        bool SelectDevice(std::string& failure);
        /// Enables required features and supported optional paths and loads the device dispatch table.
        ///
        /// @param failure Receives the initialization diagnostic on failure.
        /// @return False if device creation fails or required functions are missing. Missing swapchain or push
        ///         functions disable those paths.
        bool CreateDevice(std::string& failure);
        /// Allocates submission tracking and per-slot command and synchronization objects.
        ///
        /// @param failure Receives the initialization diagnostic on failure.
        /// @return True when every slot and the completion timeline are ready.
        bool CreateFrameSlots(std::string& failure);
        /// Creates the descriptor layouts, pipeline compiler and transparent placeholder textures.
        ///
        /// @param failure Receives the initialization diagnostic on failure.
        /// @return False if layout or placeholder creation fails.
        bool CreateDrawResources(std::string& failure);
        /// Opens the next recording slot if necessary, including for uploads between frames.
        ///
        /// Reusing a slot waits for its timeline signal before resetting command buffers, descriptors and
        /// streaming offsets.
        ///
        /// @return True if a command buffer is ready, false after device, wait or recording failure.
        bool EnsureFrame();
        /// Resets and writes one of the current slot's timestamps, where timing is available.
        ///
        /// @param commands Command buffer outside any rendering, at the point to time.
        /// @param which Entry to write.
        /// @param stage Stage after whose work the time is taken.
        void WriteTimestamp(VkCommandBuffer commands, Timestamp which, VkPipelineStageFlagBits stage);
        /// Reports the GPU time of a completed slot's frame to the abstraction.
        ///
        /// Frames the GPU began before the last one ended count from that end, so that a timestamp at the head
        /// of the queue, taken while earlier work still drains, adds nothing twice.
        ///
        /// @param slot Slot whose submission has completed.
        void MeasureFrame(FrameSlot& slot);
        /// Checks mandatory device extensions and the associated feature bits.
        ///
        /// @param candidate Physical device to test.
        /// @return True if the device advertises and supports every required feature.
        bool DeviceHasRequirements(VkPhysicalDevice candidate) const;
        /// Checks whether shader libraries can provide fallback pipelines during compilation.
        ///
        /// @param candidate Physical device to test.
        /// @return True for the required library extensions, enabled feature support and advertised fast linking.
        bool DeviceLinksQuickly(VkPhysicalDevice candidate) const;
        /// Checks surface access and swapchain support for a graphics queue.
        ///
        /// @param candidate Physical device to test.
        /// @param family Queue family index on the candidate device.
        /// @return True if a surface exists and the queue and device support presentation to it.
        bool DeviceCanPresent(VkPhysicalDevice candidate, std::uint32_t family) const;
        /// Looks for a ten-bit surface format with the HDR10 ST2084 colour space and records the capability when
        /// found.
        void FindHDRFormat();
        /// Reuses or rebuilds the swapchain for the current window size, pacing and colour space.
        ///
        /// @return True if an image can be acquired, false while minimized or when capabilities, formats or
        ///         creation prevent presentation.
        /// @note The title's SDR image is already display encoded. RecordPresentation() blits its normalized
        ///       colour channels directly to a UNORM surface without an additional transfer function.
        bool UpdateSwapchain();
        /// Releases the per-image presentation semaphores and swapchain.
        ///
        /// @note The device must have finished using the images.
        void DestroySwapchain();
        /// Clears the acquired image to black, fits the source centrally and transitions the image for
        /// presentation.
        ///
        /// @param source Completed frame target or null to show black.
        /// @param aspect Display width divided by height, zero to use the source dimensions.
        /// @param image Acquired swapchain image to transition and fill.
        void RecordPresentation(Target* source, float aspect, const SwapchainImage& image);
        /// Allocates an attachment and its views.
        ///
        /// @param target Empty image record, released by the caller even on failure.
        /// @param description Format and dimensions of the parent target.
        /// @param samples One for a resolved image, otherwise a supported raster count.
        /// @return Vulkan result of allocation, binding and view creation.
        VkResult AllocateAttachment(Attachment& target, const TargetDescription& description, VkSampleCountFlagBits samples);

        /// @param target Image no longer in flight, including partially initialized allocations.
        void DestroyAttachment(Attachment& target);

        /// Releases both views, the attachment image and its allocation, then resets the record.
        ///
        /// @param target Complete or partially created target no longer in GPU use.
        void DestroyTargetResources(Target& target);
        /// Releases the sampled view, image and allocation, then resets the record.
        ///
        /// @param texture Complete or partially created texture no longer in GPU use.
        void DestroyTextureResources(Texture& texture);
        /// Releases the buffer and backing allocation, then resets the record.
        ///
        /// @param buffer Complete or partially created buffer no longer in GPU use.
        void DestroyBufferResources(Buffer& buffer);
        /// Retains a destruction action until the next submission completes or the device shuts down.
        ///
        /// The next submission covers any commands already recorded but still pending.
        ///
        /// @param destroy Cleanup callback retaining all resources it will need.
        void Defer(std::function<void()> destroy);
        /// Runs and removes destruction actions whose timeline values have been reached.
        void ReleaseFinished();
        /// Orders the target's next use after its preceding accesses and records the new layout.
        ///
        /// Even when the layout stays the same the barrier makes earlier pass writes visible.
        ///
        /// @param target Attachment whose current layout is tracked by the backend.
        /// @param layout Layout required for the next use.
        void Transition(Target& target, VkImageLayout layout);
        /// Records a barrier for an explicit image range using the access scopes of both layouts.
        ///
        /// @param commands Recording command buffer outside a rendering scope.
        /// @param image Image whose selected subresources change use.
        /// @param range Aspects, levels and layers covered by the barrier.
        /// @param from Current layout of the selected range.
        /// @param to Layout required after the barrier.
        void Transition(VkCommandBuffer commands, VkImage image, VkImageSubresourceRange range, VkImageLayout from, VkImageLayout to);
        /// Transitions available pass attachments and starts dynamic rendering with their existing contents.
        void BeginRendering();
        /// Ends dynamic rendering for a barrier or copy without closing the logical pass.
        void SuspendRendering();
        /// Restarts rendering with the saved attachments if a pass remains open.
        void ResumeRendering();
        /// Snapshots an attachment into a reusable target before a draw samples it.
        ///
        /// @param target Attachment read by the same draw that writes it.
        /// @return Borrowed copy in shader-read layout, or null if no copy could be created.
        /// @note A successful copy suspends rendering. Resume after all sampling barriers are recorded.
        Target* CopyOf(Target& target);
        /// Reserves aligned mapped bytes in the open frame, growing its block list as needed.
        ///
        /// @param size Number of contiguous bytes needed.
        /// @param alignment Required nonzero alignment in bytes.
        /// @return A writable range until slot reuse, or an empty allocation after a creation or mapping failure.
        StreamAllocation Stream(VkDeviceSize size, VkDeviceSize alignment);
        /// Chooses compatible memory, relaxing the property mask only if no preferred type exists.
        ///
        /// @param requirements Size and compatible types reported for the image or buffer.
        /// @param wanted Preferred memory property flags.
        /// @param fallback Property flags to try when no preferred type matches.
        /// @return Owned device memory, or VK_NULL_HANDLE if there is no suitable type or allocation fails.
        VkDeviceMemory Allocate(const VkMemoryRequirements& requirements, VkMemoryPropertyFlags wanted, VkMemoryPropertyFlags fallback);
        /// Finds or creates a sampler for a portable description.
        ///
        /// @param description Filtering, addressing, border and mip settings.
        /// @return Cached sampler, or VK_NULL_HANDLE on a creation failure that stops rendering.
        VkSampler Sampler(const SamplerDescription& description);
        /// Checks the optional push descriptor extension and the device limit for texture bindings.
        ///
        /// @param candidate Physical device to test.
        /// @return True if the device can cover the complete texture binding range.
        bool DevicePushesDescriptors(VkPhysicalDevice candidate) const;
        /// Prepares one write covering the consecutive texture bindings for an update or push.
        ///
        /// @param key Texture views and samplers in binding order.
        /// @param set Destination descriptor set, or null for a push.
        /// @param writes Output storage that must stay at the same address through the Vulkan call.
        void Describe(const DescriptorKey& key, VkDescriptorSet set, DescriptorWrites& writes) const;
        /// Reuses or creates a texture set in the active frame slot.
        ///
        /// @param key Texture views and samplers in binding order.
        /// @return Borrowed set until slot reset, or VK_NULL_HANDLE on allocation failure.
        VkDescriptorSet DescriptorSet(const DescriptorKey& key);
        /// Allocates from the current frame's pools, advancing to a new pool when necessary.
        ///
        /// @param layout Layout of the requested texture or uniform set.
        /// @return Set valid until slot reset, or VK_NULL_HANDLE if a new pool cannot be created.
        VkDescriptorSet AllocateSet(VkDescriptorSetLayout layout);
        /// Reuses the last matching dynamic uniform set or finds or creates it in the active slot.
        ///
        /// @param key Stream buffers and ranges, excluding the draw's dynamic offsets.
        /// @return Borrowed set until slot reset, or VK_NULL_HANDLE on allocation failure.
        VkDescriptorSet UniformSet(const UniformKey& key);
        /// Records a texture descriptor push unless the same bindings were pushed last.
        ///
        /// @param key Texture views and samplers in binding order.
        void PushDescriptors(const DescriptorKey& key);
        /// Selects where an upload can run without overtaking a read.
        ///
        /// @param used Last playback frame that read this resource.
        /// @return The main command buffer after a read this frame, otherwise the early upload buffer.
        /// @note When using the main commands, rendering is suspended. Resume after the copy and barriers.
        VkCommandBuffer UploadCommands(std::uint64_t used);
        /// Selects the native format, using the sampled depth-stencil format chosen at initialization.
        ///
        /// @param format Portable pixel format.
        /// @return Corresponding Vulkan format or VK_FORMAT_UNDEFINED for an unknown format.
        VkFormat VulkanFormat(Format format) const;
        /// Searches the resource's allowed memory types for all required flags.
        ///
        /// @param allowed Bit mask of memory type indices permitted for this resource.
        /// @param wanted Flags that every matching type must provide.
        /// @return First matching type index, or UINT32_MAX if none match.
        std::uint32_t MemoryType(std::uint32_t allowed, VkMemoryPropertyFlags wanted) const;
        /// Logs the first fatal device operation and stops further recording while the title continues.
        ///
        /// @param operation Failed Vulkan operation for the log.
        /// @param result Error code returned by the operation.
        void Fail(const char* operation, VkResult result);
        /// Waits for outstanding work and discards the lost surface and swapchain, allowing later restoration.
        void LoseSurface();
        /// Attempts to recreate a previously lost surface when the native window is available again.
        ///
        /// @return True if the new surface supports the selected queue. False if recovery is unnecessary or must
        ///         wait.
        bool RestoreSurface();

        /// Owned system loader and dispatch table retained through all resource destruction.
        std::unique_ptr<VulkanLoader> vulkan;
        /// Borrowed platform window for sizing and surface creation, null for headless operation.
        platform::Window* window;
        bool paced;                                          ///< Whether the next swapchain should wait for vertical blank.
        bool linearDerivatives = false;                      ///< Compute pipelines can take derivatives over consecutive groups of four lanes.
        std::uint32_t apiVersion = VK_API_VERSION_1_1;       ///< Core version supported by both instance and device.
        VkInstance instance = VK_NULL_HANDLE;                ///< Vulkan instance used for device discovery and window integration.
        VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE; ///< Optional validation message sink.
        VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;    ///< Selected adapter satisfying the rendering requirements.
        /// Memory types and heaps available on the selected adapter.
        VkPhysicalDeviceMemoryProperties memoryProperties{};
        std::uint32_t queueFamily = 0;    ///< Graphics queue family, also used for presentation when possible.
        VkDevice device = VK_NULL_HANDLE; ///< Logical device owning the drawing resources.
        VkQueue queue = VK_NULL_HANDLE;   ///< Submission queue shared by transfers, draws and presentation.
        /// Completion semaphore for slot reuse and deferred resource destruction.
        VkSemaphore timeline = VK_NULL_HANDLE;
        /// Each slot's frame timestamps, at Timestamp offsets from the slot's first; null without timing.
        VkQueryPool timestamps = VK_NULL_HANDLE;
        std::uint64_t timestampMask = 0; ///< Bits the graphics queue's timestamps keep.
        double timestampPeriod = 0;      ///< Nanoseconds per timestamp tick.
        std::uint64_t lastFrameEnd = 0;  ///< Tick at which the last measured frame's work ended, zero before one.
        std::uint64_t submitted = 0;     ///< Most recent timeline value submitted to the graphics queue.
        /// Frame resources indexed cyclically by playback frame number.
        std::array<FrameSlot, FramesInFlight> slots;
        FrameSlot* frame = nullptr; ///< Current recording slot, null between submissions until the next use.
        /// Live attachments and internal copies indexed by target identifier.
        std::unordered_map<std::uint32_t, Target> targets;
        std::vector<Deferred> deferred; ///< Actions waiting for GPU completion before releasing resources.
        /// Live modules by shader identifier, also borrowed by the pipeline compiler.
        std::unordered_map<std::uint32_t, VkShaderModule> shaders;
        /// Sampled images by texture identifier, including the transparent placeholders.
        std::unordered_map<std::uint32_t, Texture> textures;
        /// Persistent vertex data indexed by buffer identifier.
        std::unordered_map<std::uint32_t, Buffer> buffers;
        /// Next identifier in the high range reserved for backend-created resources.
        std::uint32_t nextInternal = 0x80000000;
        /// Transparent black fallback image for each texture shape.
        std::array<TextureHandle, 3> emptyTextures{};
        /// Whether to push texture bindings directly using VK_KHR_push_descriptor.
        ///
        /// RUNNER_PUSH_DESCRIPTORS=0 forces pooled texture sets. Dynamic uniform sets always use pools reset each
        /// frame.
        bool pushDescriptors = false;
        /// Avoid a descriptor write spanning consecutive texture bindings on affected devices.
        bool separateTextureWrites = false;
        std::optional<DescriptorKey> pushed;              ///< Last texture bindings pushed in this command buffer.
        VkDescriptorSet boundTextureSet = VK_NULL_HANDLE; ///< Texture descriptor set currently bound when using pools.
        UniformKey lastUniformKey;                        ///< Buffer and range pairs used by the most recent uniform set lookup.
        VkDescriptorSet lastUniformSet = VK_NULL_HANDLE;  ///< Cached result for lastUniformKey.
        VkDescriptorSet boundUniformSet = VK_NULL_HANDLE; ///< Dynamic uniform set currently bound for draws.
        /// Vertex and fragment byte offsets used at the last uniform binding.
        std::array<std::uint32_t, 2> boundUniformOffsets{};
        /// Fragment texture set layout, optionally configured for push descriptors.
        VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
        VkDescriptorSetLayout uniformSetLayout = VK_NULL_HANDLE; ///< Layout of the two dynamic uniform buffer bindings.
        /// Shared pipeline layout with textures first and uniforms second.
        VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
        std::unique_ptr<VulkanPipelines> pipelines; ///< Compiler and caches using this device and pipeline layout.
        /// Forces supplied fallback shaders for comparison with specialized shaders when
        /// RUNNER_FALLBACK_SHADERS=always and fast linking is available.
        bool fallbackAlways = false;
        /// Reusable device samplers by portable description.
        std::unordered_map<SamplerDescription, VkSampler, SamplerHash> samplers;
        /// Sampleable combined attachment format, preferring D24S8 over D32S8.
        VkFormat depthStencilFormat = VK_FORMAT_UNDEFINED;
        /// Required streaming alignment for dynamic uniform offsets, at least 16 bytes.
        VkDeviceSize uniformAlignment = 256;
        std::uint8_t rasterSamples = 1;            ///< Active sample count shared by the pass's attachments and pipeline.
        Format attachmentFormat = Format::Unknown; ///< Colour attachment of the active pass, Unknown if absent.
        Format materialFormat = Format::Unknown;   ///< Material attachment of the active pass, Unknown if absent.
        std::optional<PassInfo> pass;              ///< Current logical pass retained across temporary rendering interruptions.
        bool rendering = false;                    ///< Whether a dynamic rendering scope is active in the command buffer.
        VkPipeline boundPipeline = VK_NULL_HANDLE; ///< Current graphics pipeline used to skip redundant binds.
        StreamedUniforms vertexUniforms;           ///< Last streamed vertex block in the active frame.
        StreamedUniforms fragmentUniforms;         ///< Last streamed fragment block in the active frame.
        /// Window presentation surface, null during surface loss or offscreen rendering.
        VkSurfaceKHR surface = VK_NULL_HANDLE;
        std::uint32_t surfaceGeneration = 0;                ///< Foreground session that supplied the current surface.
        vulkan::PresentationQueues queues;                  ///< Independent presentation queues when available.
        vulkan::Queue computeQueue;                         ///< Optional queue reserved exclusively for observer compute.
        std::uint32_t computeQueueIndex = 0;                ///< Index in its family after presentation reservations.
        bool separatePresentation = false;                  ///< Both presentation queues were reserved.
        std::uint32_t presentQueueIndex = 0;                ///< Queue number within the presentation family.
        std::uint32_t acquireQueueIndex = 0;                ///< Queue number within the acquisition family.
        PassObserver* presenterOwner = nullptr;             ///< Owner of any borrowed presentation functions.
        vulkan::Presentation* requestedPresenter = nullptr; ///< Selection for the next image.
        vulkan::Presentation* presenter = nullptr;          ///< Owner of the current swapchain if external.
        vulkan::SwapchainFunctions functions;               ///< Vulkan loader or selected presentation provider.
        VkSwapchainKHR swapchain = VK_NULL_HANDLE;          ///< Images acquired and presented on the current surface.
        VkFormat swapchainFormat = VK_FORMAT_UNDEFINED;     ///< Eight-bit UNORM format selected for SDR presentation.
        bool colourSpaces = false;                          ///< Whether the instance supports swapchain colour spaces beyond sRGB.
        VkFormat hdrFormat = VK_FORMAT_UNDEFINED;           ///< Supported ten-bit HDR10 surface format, undefined if absent.
        bool hdr10 = false;                                 ///< Whether to use the HDR10 format and colour space for the swapchain.
        /// Selected pacing mode, falling back to FIFO when immediate and mailbox are unavailable.
        VkPresentModeKHR presentMode = VK_PRESENT_MODE_FIFO_KHR;
        vulkan::SwapchainSurface swapchainSurface;   ///< Window and effective presentation dimensions.
        std::vector<SwapchainImage> swapchainImages; ///< Images and completion semaphores indexed by acquisition result.
        bool swapchainStale = false;                 ///< Whether the next presentation must rebuild the swapchain.
        VkSampleCountFlags sampledDepthCounts = 0;   ///< Raster sample counts with shader-readable depth attachments.
        Capabilities capabilities;                   ///< Device limits and features exposed to the portable renderer.
        bool lost = false;                           ///< Whether a fatal Vulkan error has stopped rendering while the title continues.
        /// Whether to retry presentation once the window regains its surface, as on Android after backgrounding.
        bool surfaceLost = false;
    };
}
