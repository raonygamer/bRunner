#pragma once

#include <runner/render/Picture.hpp>
#include <vulkan/vulkan.h>

namespace runner::render::vulkan
{
    /// @param source Colour image dimensions, both nonzero.
    /// @param output Swapchain image dimensions.
    /// @param aspect Display aspect, or zero for the source aspect.
    /// @return The same centred blit for source frames and interpolated frames.
    inline VkImageBlit PictureBlit(Extent source, VkExtent2D output, float aspect) noexcept
    {
        const double shown = aspect > 0.f ? double(aspect) : double(source.Width) / source.Height;
        const auto fitted = FitPicture({ output.width, output.height }, shown);
        const auto left = static_cast<std::int32_t>((output.width - fitted.Width) / 2);
        const auto top = static_cast<std::int32_t>((output.height - fitted.Height) / 2);
        return {
            .srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
            .srcOffsets = { { 0, 0, 0 }, { static_cast<std::int32_t>(source.Width), static_cast<std::int32_t>(source.Height), 1 } },
            .dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
            .dstOffsets = { { left, top, 0 }, { left + static_cast<std::int32_t>(fitted.Width), top + static_cast<std::int32_t>(fitted.Height), 1 } },
        };
    }

    /// @param region Destination rectangle from PictureBlit.
    /// @param output Swapchain image dimensions.
    /// @return Whether the blit leaves no border pixels to clear.
    constexpr bool CoversOutput(const VkImageBlit& region, VkExtent2D output) noexcept
    {
        const auto& bounds = region.dstOffsets;
        return bounds[0].x == 0 && bounds[0].y == 0 && bounds[1].x == static_cast<std::int32_t>(output.width) && bounds[1].y == static_cast<std::int32_t>(output.height);
    }
}
