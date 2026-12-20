#pragma once
#include <algorithm>
#include <cmath>
#include <runner/render/RenderTypes.hpp>

namespace runner::render
{
    /// @param output Drawable pixel dimensions.
    /// @param aspect Aspect ratio of the picture after presentation.
    /// @return Largest centred picture at the requested aspect, rounded to whole pixels.
    inline Extent FitPicture(Extent output, double aspect) noexcept
    {
        if (!output.Width || !output.Height || !(aspect > 0.) || !std::isfinite(aspect))
            return {};
        const auto width = std::min(double(output.Width), output.Height * aspect);
        return { std::max(1u, static_cast<std::uint32_t>(std::round(width))), std::max(1u, static_cast<std::uint32_t>(std::round(width / aspect))) };
    }
}
