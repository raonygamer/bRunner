#pragma once

#include <cstdint>

namespace runner::nv2a
{
    /// Dimensions of a draw sampling a previously rendered color target, in title pixels.
    struct TargetRead
    {
        std::uint32_t SourceWidth = 0;       ///< Width of the sampled color target.
        std::uint32_t SourceHeight = 0;      ///< Height of the sampled color target.
        std::uint32_t DestinationWidth = 0;  ///< Width of the surface being drawn into.
        std::uint32_t DestinationHeight = 0; ///< Height of the surface being drawn into.
        std::uint32_t SceneWidth = 0;        ///< Width of the back buffer the title presents.
        std::uint32_t SceneHeight = 0;       ///< Height of the back buffer the title presents.
        /// Rendered pixels per title pixel across the sampled target.
        float Scale = 1.0f;
    };

    /// Box filter applied to each texture lookup of a scaled color target.
    struct ResampleKernel
    {
        float Footprint = 0.0f; ///< Width of the averaging box in title pixels.
        float Density = 0.0f;   ///< Samples per rendered pixel along each axis.
    };

    /// Decides whether a draw should average a box of samples for each lookup on a scaled color target.
    ///
    /// @note Runs on the GPU thread for eligible target reads. Keep the callback fast and stateless.
    /// @param read Dimensions and scale for this draw.
    /// @param kernel Receives a positive footprint and density when averaging is requested.
    /// @return True to request averaging, false to retain a single lookup.
    using TargetResampling = bool (*)(const TargetRead& read, ResampleKernel& kernel);
}
