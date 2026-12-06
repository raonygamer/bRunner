#pragma once

#include <cstdint>

namespace brunner::nv2a
{
    // A draw sampling a color target the title drew, its sizes in the title's pixels: the
    // target read, the target drawn into, and the surface the title presents.
    struct TargetRead
    {
        std::uint32_t SourceWidth = 0;
        std::uint32_t SourceHeight = 0;
        std::uint32_t DestinationWidth = 0;
        std::uint32_t DestinationHeight = 0;
        std::uint32_t SceneWidth = 0;
        std::uint32_t SceneHeight = 0;
        // Rendered pixels per title pixel of the target read.
        float Scale = 1.0f;
    };

    // How each of the draw's taps on the target averages it: over a box Footprint title
    // pixels wide, with Density taps a rendered pixel along each axis.
    struct ResampleKernel
    {
        float Footprint = 0.0f;
        float Density = 0.0f;
    };

    // Decides whether a target read averages a box of taps for each of the title's, where
    // the target is rendered above the title's resolution: true, filling kernel, where it
    // does. Called on the GPU's thread for each draw that samples a target; returns quickly
    // and keeps no state.
    using TargetResampling = bool (*)(const TargetRead& read, ResampleKernel& kernel);
}
