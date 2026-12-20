#pragma once

#include <cstdint>
#include <string>

// The vocabulary of the renderer abstraction. Nothing here names a graphics API: backends
// translate it to their own.
namespace runner::render
{
    /// Graphics implementation selected by the renderer.
    enum class BackendKind : std::uint8_t
    {
        Vulkan, ///< Vulkan graphics device.
        OpenGL, ///< Reserved for an OpenGL backend.
        Null    ///< Keeps the title running without drawing.
    };

    /// Pixel storage shared by textures, render targets and pipeline descriptions.
    enum class Format : std::uint8_t
    {
        Unknown,         ///< Unspecified format or absent pass attachment.
        BGRA8,           ///< Eight bits per channel with blue in the low byte, matching console A8R8G8B8.
        Depth24Stencil8, ///< Combined 24-bit depth and 8-bit stencil.
        Depth16,         ///< Sixteen-bit depth without stencil.
        BC1,             ///< Texture-only 4 by 4 blocks of 8 bytes with optional one-bit alpha.
        BC2,             ///< Texture-only 4 by 4 blocks of 16 bytes with explicit four-bit alpha.
        BC3,             ///< Texture-only 4 by 4 blocks of 16 bytes with interpolated alpha.
        RGB10A2,         ///< Ten bits per colour channel with red lowest and two alpha bits, used for HDR10 output.
        BC7,             ///< Texture-only 4 by 4 blocks of 16 bytes with partitioned endpoints.
        /// Sixteen normalized bits per channel with red lowest. Clamps and blends as BGRA8 does, with finer steps.
        RGBA16
    };

    /// Device limits and optional features used to select supported drawing paths.
    ///
    /// @note Query the feature flags before using optional functionality, even on a known backend.
    struct Capabilities
    {
        BackendKind Backend = BackendKind::Null; ///< Active graphics implementation.
        std::string DeviceName;                  ///< Diagnostic name of the selected device, or "none" for the null renderer.
        std::uint32_t MaxTargetSize = 0;         ///< Maximum width or height of a target in pixels.
        /// Support for BC1, BC2, BC3 and BC7 textures.
        bool BlockCompression = false;
        bool DepthClamp = false; ///< Whether depth outside the clip range can be clamped to the nearest limit.
        /// Whether a draw can use DrawCall::Fallback while its specialized pipeline builds.
        bool FallbackShaders = false;
        bool Buffers = false; ///< Support for persistent vertex buffers. Otherwise each draw supplies its vertex data.
        /// Whether the display path accepts RGB10A2 frames encoded as HDR10 with PQ and BT.2020 primaries.
        bool HDROutput = false;
        float MaxAnisotropy = 1.0f;     ///< Highest supported texture filtering ratio.
        bool Compute = false;           ///< The active graphics queue accepts compute commands.
        bool RayQueries = false;        ///< Inline triangle queries and sampled depth are available to observer programs.
        bool SampleShading = false;     ///< Fragment programs can evaluate individual samples.
        std::uint32_t SampleCounts = 1; ///< Bitwise union of counts supported by both colour and depth attachments.
        /// Whether the backend measures the GPU time of its frames, as Renderer::GetFrameTime reports.
        bool FrameTiming = false;
        /// Highest available precision for title colour surfaces: RGBA16 where the device renders, blends, filters and
        /// copies it at every sample count BGRA8 has, otherwise BGRA8. Every BGRA8 value is exact in RGBA16.
        Format TitleColor = Format::BGRA8;
    };

    /// Tests whether a format contains depth samples.
    ///
    /// @param format Storage format to classify.
    /// @return True for either supported depth format.
    constexpr bool IsDepth(Format format) noexcept
    {
        return format == Format::Depth24Stencil8 || format == Format::Depth16;
    }

    /// Tests whether a texture stores texels in compressed blocks.
    ///
    /// @param format Storage format to classify.
    /// @return True for formats stored in 4 by 4 blocks.
    constexpr bool IsBlockCompressed(Format format) noexcept
    {
        return format == Format::BC1 || format == Format::BC2 || format == Format::BC3 || format == Format::BC7;
    }

    /// Dimensions of a two-dimensional image or drawing area.
    struct Extent
    {
        std::uint32_t Width = 0;  ///< Horizontal pixel count.
        std::uint32_t Height = 0; ///< Vertical pixel count.

        /// Compares two image sizes.
        ///
        /// @return True when both dimensions agree.
        friend bool operator==(const Extent&, const Extent&) = default;
    };

    /// Region in target pixels measured from the top left.
    struct Rect
    {
        std::int32_t X = 0;       ///< Left edge, increasing to the right.
        std::int32_t Y = 0;       ///< Top edge, increasing downwards.
        std::uint32_t Width = 0;  ///< Horizontal pixel count.
        std::uint32_t Height = 0; ///< Vertical pixel count.
    };

    /// Identifier for a render target owned by the backend.
    struct TargetHandle
    {
        std::uint32_t Value = 0; ///< Renderer-assigned identifier, zero for an absent target.

        /// Tests whether a target was specified.
        ///
        /// @return True for a nonzero identifier, even if allocation failed or the target was destroyed.
        explicit operator bool() const noexcept
        {
            return Value != 0;
        }

        /// Compares target identities.
        ///
        /// @return True for matching identifiers, including two empty handles.
        friend bool operator==(const TargetHandle&, const TargetHandle&) = default;
    };

    /// Allocation parameters and title resource identity of a render target.
    struct TargetDescription
    {
        Extent Size;                          ///< Target dimensions in pixels.
        Format PixelFormat = Format::Unknown; ///< Colour or depth and stencil storage required by the pass.
        /// Title address represented by this target, such as surface data, for diagnostics and observers.
        std::uint32_t TitleAddress = 0;
        std::uint8_t Samples = 1; ///< Raster samples per pixel. Sampling and presentation always use the resolve.
    };

    /// Selects the aspects, replacement values and pixel region for a pass clear.
    struct ClearValues
    {
        bool Color = false;            ///< Whether to replace the colour channels.
        bool Depth = false;            ///< Whether to replace the depth samples.
        bool Stencil = false;          ///< Whether to replace the stencil samples.
        float ColorValue[4] = {};      ///< Red, green, blue and alpha components in [0, 1].
        float DepthValue = 1.0f;       ///< Replacement depth in [0, 1].
        std::uint8_t StencilValue = 0; ///< Replacement stencil bits.
        Rect Area;                     ///< Region of the targets to clear in pixels.
    };
}
