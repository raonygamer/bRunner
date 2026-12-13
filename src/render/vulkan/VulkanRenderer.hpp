#pragma once

#include "render/vulkan/VulkanLoader.hpp"
#include "render/vulkan/VulkanPipelines.hpp"
#include <runner/platform/Window.hpp>
#include <runner/render/Backend.hpp>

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
    // The Vulkan backend. Needs a Vulkan 1.1 device with the extensions for dynamic
    // rendering, synchronization2, timeline semaphores and extended dynamic state, which
    // later versions made core. Records each frame
    // into one command buffer, after a second one that holds the frame's texture uploads,
    // and keeps up to FramesInFlight frames on the GPU. With a window, presents into its
    // swapchain, scaling the title's image to fit; without one, or where the device
    // cannot present to it, renders offscreen.
    //
    // Draws stream their vertices, indices and uniforms through a buffer each frame slot
    // owns. Pipelines are VulkanPipelines', made ahead of draws where earlier runs used
    // them; everything else a draw sets is dynamic state.
    class VulkanRenderer final : public Backend
    {
    public:
        static constexpr std::uint32_t FramesInFlight = 2;

        // Fails with nullptr, and the reason in failure, where the system has no suitable
        // Vulkan device. window may be null; it must outlive the renderer. Unpaced, the
        // swapchain presents without waiting for the display where the device can.
        static std::unique_ptr<VulkanRenderer> Create(platform::Window* window, bool paced, std::string& failure);

        // Whether frames reach the window.
        bool Presents() const noexcept
        {
            return surface != VK_NULL_HANDLE;
        }

        ~VulkanRenderer() override;

        const Capabilities& GetCapabilities() const noexcept override
        {
            return capabilities;
        }

        void CreateTarget(TargetHandle target, const TargetDescription& description) override;
        void DestroyTarget(TargetHandle target) override;
        void CreateShader(ShaderHandle shader, ShaderStage stage, std::span<const std::uint32_t> module) override;
        void DestroyShader(ShaderHandle shader) override;
        void PrepareFallback(ShaderHandle shader) override;
        void CreateTexture(TextureHandle texture, const TextureDescription& description) override;
        void UpdateTexture(TextureHandle texture, std::uint32_t level, std::uint32_t face, std::span<const std::byte> texels, std::uint32_t rowPitch) override;
        void DestroyTexture(TextureHandle texture) override;
        void CreateBuffer(BufferHandle buffer, std::size_t size) override;
        void UpdateBuffer(BufferHandle buffer, std::size_t offset, std::span<const std::byte> bytes) override;
        void DestroyBuffer(BufferHandle buffer) override;

        void BeginFrame(const FrameInfo& frame) override;
        void BeginPass(const PassInfo& pass) override;
        void Clear(const PassInfo& pass, const ClearValues& values) override;
        void Draw(const PassInfo& pass, const DrawCall& call) override;
        void EndPass(const PassInfo& pass) override;
        void Present(const PresentInfo& present) override;

    private:
        struct Target
        {
            TargetDescription Description;
            VkImage Image = VK_NULL_HANDLE;
            VkImageView View = VK_NULL_HANDLE;
            // The depth aspect alone, for a depth and stencil target sampled as a texture;
            // View for others.
            VkImageView SampleView = VK_NULL_HANDLE;
            VkDeviceMemory Memory = VK_NULL_HANDLE;
            VkImageLayout Layout = VK_IMAGE_LAYOUT_UNDEFINED;
            // A target of the same shape that draws sampling this one, while it is their
            // own attachment, read; made the first time one does.
            TargetHandle Copy;
        };

        struct Texture
        {
            TextureDescription Description;
            VkImage Image = VK_NULL_HANDLE;
            VkImageView View = VK_NULL_HANDLE;
            VkDeviceMemory Memory = VK_NULL_HANDLE;
            // The last frame a draw sampled it in. Updates after that, in the same frame,
            // are recorded in order with the draws rather than ahead of them.
            std::uint64_t SampledFrame = ~std::uint64_t{ 0 };
        };

        struct Buffer
        {
            VkBuffer Handle = VK_NULL_HANDLE;
            VkDeviceMemory Memory = VK_NULL_HANDLE;
            VkDeviceSize Size = 0;
            // The last frame a draw read it in, as for textures.
            std::uint64_t ReadFrame = ~std::uint64_t{ 0 };
        };

        // A persistently mapped buffer draws stream data through.
        struct StreamBlock
        {
            VkBuffer Buffer = VK_NULL_HANDLE;
            VkDeviceMemory Memory = VK_NULL_HANDLE;
            std::byte* Mapped = nullptr;
            VkDeviceSize Size = 0;
        };

        struct StreamAllocation
        {
            VkBuffer Buffer = VK_NULL_HANDLE;
            VkDeviceSize Offset = 0;
            std::byte* Pointer = nullptr;
        };

        // What a draw's texture set, binding::TextureSet, holds; draws that hold the same
        // share one set a frame, or one push.
        struct DescriptorKey
        {
            std::array<VkImageView, binding::TextureSlots> Views{};
            std::array<VkSampler, binding::TextureSlots> Samplers{};

            friend bool operator==(const DescriptorKey&, const DescriptorKey&) = default;
        };

        // The writes of a key's descriptors, which point into their own array: not to be
        // copied once described.
        struct DescriptorWrites
        {
            std::array<VkDescriptorImageInfo, binding::TextureSlots> Images{};
            VkWriteDescriptorSet Write{};
        };

        struct DescriptorKeyHash
        {
            std::size_t operator()(const DescriptorKey& key) const noexcept;
        };

        // What a draw's uniform set, binding::UniformSet, holds: the streaming buffers its
        // uniforms are in and their sizes. Each draw binds it with the uniforms' offsets,
        // which change from draw to draw, as dynamic offsets, so that draws share it.
        struct UniformKey
        {
            VkBuffer VertexUniforms = VK_NULL_HANDLE;
            VkBuffer FragmentUniforms = VK_NULL_HANDLE;
            VkDeviceSize VertexRange = 0;
            VkDeviceSize FragmentRange = 0;

            friend bool operator==(const UniformKey&, const UniformKey&) = default;
        };

        struct UniformKeyHash
        {
            std::size_t operator()(const UniformKey& key) const noexcept;
        };

        struct SamplerHash
        {
            std::size_t operator()(const SamplerDescription& description) const noexcept;
        };

        // The uniforms a draw streamed, for the next draw with the same version to reuse.
        struct StreamedUniforms
        {
            std::uint64_t Version = 0;
            VkBuffer Buffer = VK_NULL_HANDLE;
            VkDeviceSize Offset = 0;
            VkDeviceSize Size = 0;
        };

        struct FrameSlot
        {
            VkCommandPool Pool = VK_NULL_HANDLE;
            VkCommandBuffer Commands = VK_NULL_HANDLE;
            // Texture uploads, submitted ahead of Commands.
            VkCommandBuffer Uploads = VK_NULL_HANDLE;
            bool UploadsBegun = false;
            // The timeline value the slot's last submission signals.
            std::uint64_t Completion = 0;
            // Signaled when the swapchain image the frame presents into is acquired.
            VkSemaphore Acquired = VK_NULL_HANDLE;
            std::vector<StreamBlock> Stream;
            std::size_t StreamBlockIndex = 0;
            VkDeviceSize StreamUsed = 0;
            std::vector<VkDescriptorPool> DescriptorPools;
            std::size_t DescriptorPoolIndex = 0;
            std::unordered_map<DescriptorKey, VkDescriptorSet, DescriptorKeyHash> DescriptorSets;
            std::unordered_map<UniformKey, VkDescriptorSet, UniformKeyHash> UniformSets;
        };

        struct SwapchainImage
        {
            VkImage Image = VK_NULL_HANDLE;
            // Signaled when the frame drawn into the image is ready to present.
            VkSemaphore Rendered = VK_NULL_HANDLE;
        };

        // Destruction of something recorded frames may still use, once they have finished.
        struct Deferred
        {
            std::uint64_t Completion;
            std::function<void()> Destroy;
        };

        VulkanRenderer(std::unique_ptr<VulkanLoader> loader, platform::Window* hostWindow, bool pacing);

        bool Initialize(std::string& failure);
        bool CreateInstance(std::string& failure);
        bool SelectDevice(std::string& failure);
        bool CreateDevice(std::string& failure);
        bool CreateFrameSlots(std::string& failure);
        bool CreateDrawResources(std::string& failure);
        // Opens the frame slot for the frame about to be recorded, if none is open, so that
        // resources can be uploaded between frames too.
        bool EnsureFrame();
        // Whether a device offers the extensions and features the renderer requires.
        bool DeviceHasRequirements(VkPhysicalDevice candidate) const;
        // Whether the device links pipelines from graphics pipeline libraries quickly.
        bool DeviceLinksQuickly(VkPhysicalDevice candidate) const;
        bool DeviceCanPresent(VkPhysicalDevice candidate, std::uint32_t family) const;
        // Finds the window's HDR10 format, where it has one, for Capabilities::HDROutput.
        void FindHDRFormat();
        // Makes the swapchain fit the window. Returns false while there is nothing to
        // present into, such as while the window is minimized.
        bool UpdateSwapchain();
        void DestroySwapchain();
        // Records the copy of source into the acquired image, fitted and letterboxed at
        // aspect, its width over its height as shown, or its pixels' own where 0.
        void RecordPresentation(Target* source, float aspect, const SwapchainImage& image);
        void DestroyTargetResources(Target& target);
        void DestroyTextureResources(Texture& texture);
        void DestroyBufferResources(Buffer& buffer);
        void Defer(std::function<void()> destroy);
        void ReleaseFinished();
        void Transition(Target& target, VkImageLayout layout);
        void Transition(VkCommandBuffer commands, VkImage image, VkImageSubresourceRange range, VkImageLayout from, VkImageLayout to);
        // Starts and stops the open pass's rendering, which barriers and copies must be
        // outside of.
        void BeginRendering();
        void SuspendRendering();
        void ResumeRendering();
        // Copies a target into its copy, outside the pass's rendering, and returns the copy
        // ready to be sampled; nullptr when the copy cannot be made.
        Target* CopyOf(Target& target);
        StreamAllocation Stream(VkDeviceSize size, VkDeviceSize alignment);
        VkDeviceMemory Allocate(const VkMemoryRequirements& requirements, VkMemoryPropertyFlags wanted, VkMemoryPropertyFlags fallback);
        VkSampler Sampler(const SamplerDescription& description);
        bool DevicePushesDescriptors(VkPhysicalDevice candidate) const;
        // The writes of key's descriptors into set, or pushed with none.
        void Describe(const DescriptorKey& key, VkDescriptorSet set, DescriptorWrites& writes) const;
        VkDescriptorSet DescriptorSet(const DescriptorKey& key);
        // A set of layout from the frame's pools; null where none can be made.
        VkDescriptorSet AllocateSet(VkDescriptorSetLayout layout);
        // The frame's uniform set for key, made on first use.
        VkDescriptorSet UniformSet(const UniformKey& key);
        // Pushes key's descriptors, unless the last push in the frame's commands was the same.
        void PushDescriptors(const DescriptorKey& key);
        // Where the frame's uploads to a resource are recorded: ahead of the frame, or in
        // order with its draws where one already read the resource, in frame used.
        VkCommandBuffer UploadCommands(std::uint64_t used);
        VkFormat VulkanFormat(Format format) const;
        std::uint32_t MemoryType(std::uint32_t allowed, VkMemoryPropertyFlags wanted) const;
        void Fail(const char* operation, VkResult result);
        // Lets the lost surface and its swapchain go, and makes a new surface once the
        // window has one again: false until then.
        void LoseSurface();
        bool RestoreSurface();

        std::unique_ptr<VulkanLoader> vulkan;
        platform::Window* window;
        bool paced;
        VkInstance instance = VK_NULL_HANDLE;
        VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
        VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
        VkPhysicalDeviceMemoryProperties memoryProperties{};
        std::uint32_t queueFamily = 0;
        VkDevice device = VK_NULL_HANDLE;
        VkQueue queue = VK_NULL_HANDLE;
        VkSemaphore timeline = VK_NULL_HANDLE;
        std::uint64_t submitted = 0;
        std::array<FrameSlot, FramesInFlight> slots;
        FrameSlot* frame = nullptr;
        std::unordered_map<std::uint32_t, Target> targets;
        std::vector<Deferred> deferred;
        std::unordered_map<std::uint32_t, VkShaderModule> shaders;
        std::unordered_map<std::uint32_t, Texture> textures;
        std::unordered_map<std::uint32_t, Buffer> buffers;
        // Handles of the objects the backend makes for itself, above those Renderer gives.
        std::uint32_t nextInternal = 0x80000000;
        // Empty textures of each type, for slots a draw leaves empty.
        std::array<TextureHandle, 3> emptyTextures{};
        // Draws push their texture descriptors into the commands, with no set to allocate,
        // where the device has VK_KHR_push_descriptor; elsewhere they allocate sets from pools
        // reset each frame. RUNNER_PUSH_DESCRIPTORS=0 allocates sets. Uniform sets are
        // allocated either way.
        bool pushDescriptors = false;
        std::optional<DescriptorKey> pushed;
        // The texture set and the uniform set bound in the frame's commands, and the key of
        // the latter, for draws that bind the same to skip the binding or the lookup.
        VkDescriptorSet boundTextureSet = VK_NULL_HANDLE;
        UniformKey lastUniformKey;
        VkDescriptorSet lastUniformSet = VK_NULL_HANDLE;
        VkDescriptorSet boundUniformSet = VK_NULL_HANDLE;
        std::array<std::uint32_t, 2> boundUniformOffsets{};
        VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
        VkDescriptorSetLayout uniformSetLayout = VK_NULL_HANDLE;
        VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
        std::unique_ptr<VulkanPipelines> pipelines;
        // Every draw with fallback shaders draws with them, to check them against the
        // specialized ones: RUNNER_FALLBACK_SHADERS=always.
        bool fallbackAlways = false;
        std::unordered_map<SamplerDescription, VkSampler, SamplerHash> samplers;
        VkFormat depthStencilFormat = VK_FORMAT_UNDEFINED;
        VkDeviceSize uniformAlignment = 256;
        // The open pass, whose rendering is open while rendering is set.
        std::optional<PassInfo> pass;
        bool rendering = false;
        VkPipeline boundPipeline = VK_NULL_HANDLE;
        StreamedUniforms vertexUniforms;
        StreamedUniforms fragmentUniforms;
        VkSurfaceKHR surface = VK_NULL_HANDLE;
        VkSwapchainKHR swapchain = VK_NULL_HANDLE;
        VkFormat swapchainFormat = VK_FORMAT_UNDEFINED;
        // Whether the instance has colour spaces beyond sRGB; the window's HDR10 format,
        // where it has one; and whether the swapchain shows HDR10.
        bool colourSpaces = false;
        VkFormat hdrFormat = VK_FORMAT_UNDEFINED;
        bool hdr10 = false;
        // Chosen with the format, on the first swapchain.
        VkPresentModeKHR presentMode = VK_PRESENT_MODE_FIFO_KHR;
        VkExtent2D swapchainExtent{};
        std::vector<SwapchainImage> swapchainImages;
        bool swapchainStale = false;
        Capabilities capabilities;
        // Set when the device fails; recording stops, and the title keeps running.
        bool lost = false;
        // Set when the window's surface is lost, as Android takes it away in the background:
        // frames are not shown until the window has one again, and a new surface is made.
        bool surfaceLost = false;
    };
}
