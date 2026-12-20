#pragma once

#include <runner/platform/Window.hpp>

namespace runner::render::vulkan
{
    /// Drawable size and image configuration accepted at the last surface check.
    struct SwapchainSurface
    {
        platform::PixelSize Window;                ///< Drawable size before rotation or clamping.
        VkExtent2D Extent{};                       ///< Effective image dimensions.
        VkSurfaceTransformFlagBitsKHR Transform{}; ///< Pre-transform applied to presented images.
        bool Review = false;                       ///< A successful acquisition or present requested a surface check.

        /// @param extent Image dimensions after resolving the surface capabilities.
        /// @param transform Transform selected for the current surface.
        /// @param stale A forced replacement, including an out-of-date result or changed presenter.
        /// @return Whether the existing chain can still serve the requested presentation.
        bool Matches(VkExtent2D extent, VkSurfaceTransformFlagBitsKHR transform, bool stale) const noexcept
        {
            return !stale && transform == Transform && extent.width == Extent.width && extent.height == Extent.height;
        }
    };
}
