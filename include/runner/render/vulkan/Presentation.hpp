#pragma once

#include <runner/Export.hpp>
#include <runner/render/PassObserver.hpp>
#include <vulkan/vulkan.h>

namespace runner::render::vulkan
{
    /// A queue reserved for one part of a presentation pipeline.
    struct Queue
    {
        VkQueue Handle = VK_NULL_HANDLE; ///< Borrowed from the renderer.
        std::uint32_t Family = 0;        ///< Device queue family.
    };

    /// Three distinct queues, with compute on the drawing queue and surface support on the presenting queue.
    struct PresentationQueues
    {
        Queue Drawing;     ///< Submissions recorded by the renderer.
        Queue Presenting;  ///< Private queue with surface and transfer support.
        Queue Acquisition; ///< Private queue for asynchronous acquisition.
    };

    /// Borrowed entry points belonging to a replacement swapchain.
    struct SwapchainFunctions
    {
        PFN_vkGetSwapchainImagesKHR Images = nullptr;                ///< Enumerates replacement images.
        PFN_vkAcquireNextImageKHR Acquire = nullptr;                 ///< Returns the next available image.
        PFN_vkQueuePresentKHR Present = nullptr;                     ///< Queues a completed frame.
        VkImageLayout FinalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR; ///< Layout expected by the receiver at queue handoff.
    };

    /// Optional device presentation integration for a pass observer. All calls run on the playback thread.
    class RUNNER_API Presentation
    {
    public:
        /// @param backend Current playback backend.
        /// @return True if a surface and independent queues are available.
        static bool IsAvailable(Backend& backend) noexcept;
        /// Selects a replacement at the next presentation. Removal of the observer releases it automatically.
        /// @param backend Current playback backend.
        /// @param owner Registered observer retaining the implementation.
        /// @param provider Presentation implementation, or null to resume ordinary presentation.
        /// @return False if unsupported or in use by a different observer.
        static bool Select(Backend& backend, PassObserver& owner, Presentation* provider) noexcept;

        /// @param info Requested swapchain. No previous chain is live.
        /// @param queues Renderer queues reserved for this provider.
        /// @param functions Replacement operations, valid until Close.
        /// @return Owned swapchain, or null to fall back to ordinary presentation.
        virtual VkSwapchainKHR Open(const VkSwapchainCreateInfoKHR& info, const PresentationQueues& queues, SwapchainFunctions& functions) noexcept = 0;
        /// @param commands Command buffer before the final transfer.
        /// @param frame Completed image and frame identity.
        virtual void Prepare(VkCommandBuffer commands, const PresentInfo& frame) noexcept = 0;
        /// Quiesces background submissions before device idle.
        virtual void Drain() noexcept = 0;
        /// Releases the swapchain and callbacks after idle.
        virtual void Close() noexcept = 0;

    protected:
        /// Lifetime belongs to the observer.
        ~Presentation() = default;
    };
}
