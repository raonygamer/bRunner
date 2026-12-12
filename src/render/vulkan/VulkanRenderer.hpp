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
        static std::unique_ptr<VulkanRenderer> create(platform::Window* window, bool paced, std::string& failure);

        // Whether frames reach the window.
        bool presents() const noexcept
        {
            return m_Surface != VK_NULL_HANDLE;
        }

        ~VulkanRenderer() override;

        const Capabilities& capabilities() const noexcept override
        {
            return m_Capabilities;
        }

        void createTarget(TargetHandle target, const TargetDescription& description) override;
        void destroyTarget(TargetHandle target) override;
        void createShader(ShaderHandle shader, ShaderStage stage, std::span<const std::uint32_t> module) override;
        void destroyShader(ShaderHandle shader) override;
        void prepareFallback(ShaderHandle shader) override;
        void createTexture(TextureHandle texture, const TextureDescription& description) override;
        void updateTexture(TextureHandle texture, std::uint32_t level, std::uint32_t face, std::span<const std::byte> texels, std::uint32_t rowPitch) override;
        void destroyTexture(TextureHandle texture) override;
        void createBuffer(BufferHandle buffer, std::size_t size) override;
        void updateBuffer(BufferHandle buffer, std::size_t offset, std::span<const std::byte> bytes) override;
        void destroyBuffer(BufferHandle buffer) override;

        void beginFrame(const FrameInfo& frame) override;
        void beginPass(const PassInfo& pass) override;
        void clear(const PassInfo& pass, const ClearValues& values) override;
        void draw(const PassInfo& pass, const DrawCall& call) override;
        void endPass(const PassInfo& pass) override;
        void present(const PresentInfo& present) override;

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

        VulkanRenderer(std::unique_ptr<VulkanLoader> vulkan, platform::Window* window, bool paced);

        bool initialize(std::string& failure);
        bool createInstance(std::string& failure);
        bool selectDevice(std::string& failure);
        bool createDevice(std::string& failure);
        bool createFrameSlots(std::string& failure);
        bool createDrawResources(std::string& failure);
        // Opens the frame slot for the frame about to be recorded, if none is open, so that
        // resources can be uploaded between frames too.
        bool ensureFrame();
        // Whether a device offers the extensions and features the renderer requires.
        bool deviceHasRequirements(VkPhysicalDevice device) const;
        // Whether the device links pipelines from graphics pipeline libraries quickly.
        bool deviceLinksQuickly(VkPhysicalDevice device) const;
        bool deviceCanPresent(VkPhysicalDevice device, std::uint32_t family) const;
        // Finds the window's HDR10 format, where it has one, for Capabilities::HDROutput.
        void findHDRFormat();
        // Makes the swapchain fit the window. Returns false while there is nothing to
        // present into, such as while the window is minimized.
        bool updateSwapchain();
        void destroySwapchain();
        // Records the copy of source into the acquired image, fitted and letterboxed at
        // aspect, its width over its height as shown, or its pixels' own where 0.
        void recordPresentation(Target* source, float aspect, const SwapchainImage& image);
        void destroyTargetResources(Target& target);
        void destroyTextureResources(Texture& texture);
        void destroyBufferResources(Buffer& buffer);
        void defer(std::function<void()> destroy);
        void releaseFinished();
        void transition(Target& target, VkImageLayout layout);
        void transition(VkCommandBuffer commands, VkImage image, VkImageSubresourceRange range, VkImageLayout from, VkImageLayout to);
        // Starts and stops the open pass's rendering, which barriers and copies must be
        // outside of.
        void beginRendering();
        void suspendRendering();
        void resumeRendering();
        // Copies a target into its copy, outside the pass's rendering, and returns the copy
        // ready to be sampled; nullptr when the copy cannot be made.
        Target* copyOf(Target& target);
        StreamAllocation stream(VkDeviceSize size, VkDeviceSize alignment);
        VkDeviceMemory allocate(const VkMemoryRequirements& requirements, VkMemoryPropertyFlags wanted, VkMemoryPropertyFlags fallback);
        VkSampler sampler(const SamplerDescription& description);
        bool devicePushesDescriptors(VkPhysicalDevice device) const;
        // The writes of key's descriptors into set, or pushed with none.
        void describe(const DescriptorKey& key, VkDescriptorSet set, DescriptorWrites& writes) const;
        VkDescriptorSet descriptorSet(const DescriptorKey& key);
        // A set of layout from the frame's pools; null where none can be made.
        VkDescriptorSet allocateSet(VkDescriptorSetLayout layout);
        // The frame's uniform set for key, made on first use.
        VkDescriptorSet uniformSet(const UniformKey& key);
        // Pushes key's descriptors, unless the last push in the frame's commands was the same.
        void pushDescriptors(const DescriptorKey& key);
        // Where the frame's uploads to a resource are recorded: ahead of the frame, or in
        // order with its draws where one already read the resource, in frame used.
        VkCommandBuffer uploadCommands(std::uint64_t used);
        VkFormat vulkanFormat(Format format) const;
        std::uint32_t memoryType(std::uint32_t allowed, VkMemoryPropertyFlags wanted) const;
        void fail(const char* operation, VkResult result);
        // Lets the lost surface and its swapchain go, and makes a new surface once the
        // window has one again: false until then.
        void loseSurface();
        bool restoreSurface();

        std::unique_ptr<VulkanLoader> m_Vulkan;
        platform::Window* m_Window;
        bool m_Paced;
        VkInstance m_Instance = VK_NULL_HANDLE;
        VkDebugUtilsMessengerEXT m_Messenger = VK_NULL_HANDLE;
        VkPhysicalDevice m_PhysicalDevice = VK_NULL_HANDLE;
        VkPhysicalDeviceMemoryProperties m_MemoryProperties{};
        std::uint32_t m_QueueFamily = 0;
        VkDevice m_Device = VK_NULL_HANDLE;
        VkQueue m_Queue = VK_NULL_HANDLE;
        VkSemaphore m_Timeline = VK_NULL_HANDLE;
        std::uint64_t m_Submitted = 0;
        std::array<FrameSlot, FramesInFlight> m_Slots;
        FrameSlot* m_Frame = nullptr;
        std::unordered_map<std::uint32_t, Target> m_Targets;
        std::vector<Deferred> m_Deferred;
        std::unordered_map<std::uint32_t, VkShaderModule> m_Shaders;
        std::unordered_map<std::uint32_t, Texture> m_Textures;
        std::unordered_map<std::uint32_t, Buffer> m_Buffers;
        // Handles of the objects the backend makes for itself, above those Renderer gives.
        std::uint32_t m_NextInternal = 0x80000000;
        // Empty textures of each type, for slots a draw leaves empty.
        std::array<TextureHandle, 3> m_EmptyTextures{};
        // Draws push their texture descriptors into the commands, with no set to allocate,
        // where the device has VK_KHR_push_descriptor; elsewhere they allocate sets from pools
        // reset each frame. RUNNER_PUSH_DESCRIPTORS=0 allocates sets. Uniform sets are
        // allocated either way.
        bool m_PushDescriptors = false;
        std::optional<DescriptorKey> m_Pushed;
        // The texture set and the uniform set bound in the frame's commands, and the key of
        // the latter, for draws that bind the same to skip the binding or the lookup.
        VkDescriptorSet m_BoundTextureSet = VK_NULL_HANDLE;
        UniformKey m_LastUniformKey;
        VkDescriptorSet m_LastUniformSet = VK_NULL_HANDLE;
        VkDescriptorSet m_BoundUniformSet = VK_NULL_HANDLE;
        std::array<std::uint32_t, 2> m_BoundUniformOffsets{};
        VkDescriptorSetLayout m_SetLayout = VK_NULL_HANDLE;
        VkDescriptorSetLayout m_UniformSetLayout = VK_NULL_HANDLE;
        VkPipelineLayout m_PipelineLayout = VK_NULL_HANDLE;
        std::unique_ptr<VulkanPipelines> m_Pipelines;
        // Every draw with fallback shaders draws with them, to check them against the
        // specialized ones: RUNNER_FALLBACK_SHADERS=always.
        bool m_FallbackAlways = false;
        std::unordered_map<SamplerDescription, VkSampler, SamplerHash> m_Samplers;
        VkFormat m_DepthStencilFormat = VK_FORMAT_UNDEFINED;
        VkDeviceSize m_UniformAlignment = 256;
        // The open pass, whose rendering is open while m_Rendering is set.
        std::optional<PassInfo> m_Pass;
        bool m_Rendering = false;
        VkPipeline m_BoundPipeline = VK_NULL_HANDLE;
        StreamedUniforms m_VertexUniforms;
        StreamedUniforms m_FragmentUniforms;
        VkSurfaceKHR m_Surface = VK_NULL_HANDLE;
        VkSwapchainKHR m_Swapchain = VK_NULL_HANDLE;
        VkFormat m_SwapchainFormat = VK_FORMAT_UNDEFINED;
        // Whether the instance has colour spaces beyond sRGB; the window's HDR10 format,
        // where it has one; and whether the swapchain shows HDR10.
        bool m_ColourSpaces = false;
        VkFormat m_HDRFormat = VK_FORMAT_UNDEFINED;
        bool m_HDR10 = false;
        // Chosen with the format, on the first swapchain.
        VkPresentModeKHR m_PresentMode = VK_PRESENT_MODE_FIFO_KHR;
        VkExtent2D m_SwapchainExtent{};
        std::vector<SwapchainImage> m_SwapchainImages;
        bool m_SwapchainStale = false;
        Capabilities m_Capabilities;
        // Set when the device fails; recording stops, and the title keeps running.
        bool m_Lost = false;
        // Set when the window's surface is lost, as Android takes it away in the background:
        // frames are not shown until the window has one again, and a new surface is made.
        bool m_SurfaceLost = false;
    };
}
