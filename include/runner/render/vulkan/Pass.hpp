#pragma once

#include <runner/Export.hpp>
#include <runner/render/PassObserver.hpp>

#include <vulkan/vulkan.h>

#include <array>
#include <optional>

/// Optional Vulkan interoperation for observer programs requiring native commands.
namespace runner::render::vulkan
{
    /// A borrowed image in shader-read layout. Both handles are valid only in the current callback.
    struct Input
    {
        VkImage Image = VK_NULL_HANDLE;        ///< Owned by the renderer. Leave its layout unchanged.
        VkImageView View = VK_NULL_HANDLE;     ///< Single mip and aspect, depth only for combined formats.
        VkFormat Format = VK_FORMAT_UNDEFINED; ///< Image storage format.
    };

    /// Access to the current submission from a pass observer. Never submit, reset or end the command buffer.
    /// Dispatch compute work between passes. Use Draw for graphics so attachment loads, resolves and tracked
    /// bindings remain consistent with the title. Keep referenced resources alive until the slot returns.
    class RUNNER_API Pass
    {
    public:
        /// Borrows an ended pass's attachments on the playback thread and prepares requested inputs for reading.
        ///
        /// @param backend Renderer supplied to the observer.
        /// @param ended Completed pass or source of the frame being presented.
        /// @param readColour Whether to sample a resolved snapshot of the colour before drawing over it.
        /// @return An empty result outside an active frame, for invalid attachments or on unsupported backends.
        static std::optional<Pass> Open(Backend& backend, const PassInfo& ended, bool readColour = false);

        /// Borrows the resolved presentation source directly for compute-only work.
        /// The colour view remains in shader-read layout. Draw is unavailable on this scope.
        ///
        /// @param backend Renderer supplied to the observer.
        /// @param frame Current presentation source.
        /// @return A read-only scope, or an empty result when the source is unavailable.
        static std::optional<Pass> Inspect(Backend& backend, const PresentInfo& frame);

        /// Blends a full-screen triangle into the original colour attachment with the observer's pipeline.
        ///
        /// @param pipeline Dynamic rendering pipeline matching ColourFormat and Samples. No depth or material attachment.
        /// @param layout Layout for the single descriptor set.
        /// @param descriptors Set zero for the triangle's shaders.
        void Draw(VkPipeline pipeline, VkPipelineLayout layout, VkDescriptorSet descriptors) const;

        /// @param source Distinct colour source to read in the current callback.
        /// @return A resolved view in shader-read layout or an empty input for invalid or aliased targets.
        Input Read(TargetHandle source) const;

        /// Borrows the presented frame's gamma lookup for matching a second image to the same output.
        ///
        /// @param frame Presentation being observed.
        /// @return Shader-readable 256 by 1 RGB ramp, or a null view for identity or an unavailable image.
        VkImageView ReadGammaRamp(const PresentInfo& frame) const noexcept;

        /// @param source Depth target prepared by Open.
        /// @return Borrowed stencil-only view, empty for targets without a readable stencil plane.
        VkImageView ReadStencil(TargetHandle source) const;

        /// @return Drawing and asynchronous compute families. Equal indices need no sharing mode.
        std::array<std::uint32_t, 2> GetQueueFamilies() const noexcept;

        /// Borrows a separate compute recording for independent work in this slot.
        /// Inputs must already be available before either submission. Share buffers across
        /// distinct families and do not use current attachments or drawing queue uploads.
        /// The first successful request replaces Commands with the recording for
        /// dependent work. Continue through this pass and discard earlier command handles.
        /// The renderer submits the preceding drawing independently and joins the
        /// recordings before the given consumer stages.
        /// @param consumers First dependent stages in the drawing submission.
        /// @return A borrowed command buffer, or null when serial recording is required.
        VkCommandBuffer BeginAsync(VkPipelineStageFlags2 consumers) noexcept;

        /// @return Core API version negotiated with this instance and device.
        std::uint32_t GetAPIVersion() const noexcept;
        /// @return Whether the device enabled KHR linear compute derivatives.
        bool HasLinearDerivatives() const noexcept;

        VkPhysicalDevice PhysicalDevice = VK_NULL_HANDLE;      ///< Device for feature, limit and memory queries.
        VkDevice Device = VK_NULL_HANDLE;                      ///< Logical device owning all resources.
        VkCommandBuffer Commands = VK_NULL_HANDLE;             ///< Recording between passes, borrowed for this callback only.
        PFN_vkGetDeviceProcAddr GetDeviceProcAddr = nullptr;   ///< Loader belonging to this device.
        std::uint32_t Slot = 0;                                ///< Recycled only after its previous submission has finished.
        std::uint32_t SlotCount = 0;                           ///< Maximum number of submissions in flight.
        VkFormat ColourFormat = VK_FORMAT_UNDEFINED;           ///< Pipeline attachment format.
        VkSampleCountFlagBits Samples = VK_SAMPLE_COUNT_1_BIT; ///< Pipeline sample count.
        Input Colour;                                          ///< Optional snapshot, empty by default.
        Input Depth;                                           ///< Resolved depth, empty for a colour-only pass.
        Input DepthSamples;                                    ///< Original samples when the device permits reading multisample depth.
        Input Material;                                        ///< Resolved material target, empty when the pass has none.

    private:
        /// Only Open may bind a pass to a renderer.
        Pass() = default;
        Backend* owner = nullptr; ///< Valid for the duration of the observer callback.
        PassInfo destination;     ///< Colour target defining the output scope.
    };
}
