#pragma once

#include <runner/nv2a/Surface.hpp>

#include <cstdint>

namespace runner::d3d
{
    /// The XDK's D3DFORMAT values the frame buffers use. Swizzled formats have linear counterparts, which render
    /// targets are.
    enum class Format : std::uint32_t
    {
        A1R5G5B5 = 0x02,     ///< Swizzled 5-bit RGB with one alpha bit.
        X1R5G5B5 = 0x03,     ///< Swizzled 5-bit RGB with an unused high bit.
        R5G6B5 = 0x05,       ///< Swizzled RGB with six green bits and five each for red and blue.
        A8R8G8B8 = 0x06,     ///< Swizzled 8-bit RGB and alpha.
        X8R8G8B8 = 0x07,     ///< Swizzled 8-bit RGB with an unused high byte.
        LIN_A1R5G5B5 = 0x10, ///< Linear 5-bit RGB with one alpha bit.
        LIN_R5G6B5 = 0x11,   ///< Linear RGB with six green bits and five each for red and blue.
        LIN_A8R8G8B8 = 0x12, ///< Linear 8-bit RGB and alpha.
        LIN_X1R5G5B5 = 0x1C, ///< Linear 5-bit RGB with an unused high bit.
        LIN_X8R8G8B8 = 0x1E, ///< Linear 8-bit RGB with an unused high byte.
        D24S8 = 0x2A,        ///< Swizzled 24-bit integer depth and 8-bit stencil.
        F24S8 = 0x2B,        ///< Swizzled 24-bit floating-point depth and 8-bit stencil.
        D16 = 0x2C,          ///< Swizzled 16-bit integer depth.
        F16 = 0x2D,          ///< Swizzled 16-bit floating-point depth.
        LIN_D24S8 = 0x2E,    ///< Linear 24-bit integer depth and 8-bit stencil.
        LIN_F24S8 = 0x2F,    ///< Linear 24-bit floating-point depth and 8-bit stencil.
        LIN_D16 = 0x30,      ///< Linear 16-bit integer depth.
        LIN_F16 = 0x31       ///< Linear 16-bit floating-point depth.
    };

    /// Selects the layout used for frame buffer allocations.
    ///
    /// @param format XDK format, swizzled or linear.
    /// @return The matching linear format, or the original value for linear or unknown formats.
    constexpr Format LinearFormat(Format format) noexcept
    {
        switch (format)
        {
        case Format::A1R5G5B5:
            return Format::LIN_A1R5G5B5;
        case Format::X1R5G5B5:
            return Format::LIN_X1R5G5B5;
        case Format::R5G6B5:
            return Format::LIN_R5G6B5;
        case Format::A8R8G8B8:
            return Format::LIN_A8R8G8B8;
        case Format::X8R8G8B8:
            return Format::LIN_X8R8G8B8;
        case Format::D24S8:
            return Format::LIN_D24S8;
        case Format::F24S8:
            return Format::LIN_F24S8;
        case Format::D16:
            return Format::LIN_D16;
        case Format::F16:
            return Format::LIN_F16;
        default:
            return format;
        }
    }

    /// Measures the storage for a single frame buffer pixel.
    ///
    /// @param format XDK format, swizzled or linear.
    /// @return Two or four bytes for supported formats, zero otherwise.
    constexpr std::uint32_t BytesPerPixel(Format format) noexcept
    {
        switch (LinearFormat(format))
        {
        case Format::LIN_A1R5G5B5:
        case Format::LIN_X1R5G5B5:
        case Format::LIN_R5G6B5:
        case Format::LIN_D16:
        case Format::LIN_F16:
            return 2;
        case Format::LIN_A8R8G8B8:
        case Format::LIN_X8R8G8B8:
        case Format::LIN_D24S8:
        case Format::LIN_F24S8:
            return 4;
        default:
            return 0;
        }
    }

    /// Maps a title format to the NV2A color target representation.
    ///
    /// @param format XDK format, swizzled or linear.
    /// @return The color format, or None for a depth or unsupported format.
    constexpr nv2a::ColorFormat ColorSurfaceFormat(Format format) noexcept
    {
        switch (LinearFormat(format))
        {
        case Format::LIN_A1R5G5B5:
        case Format::LIN_X1R5G5B5:
            return nv2a::ColorFormat::X1R5G5B5_Z1R5G5B5;
        case Format::LIN_R5G6B5:
            return nv2a::ColorFormat::R5G6B5;
        case Format::LIN_A8R8G8B8:
            return nv2a::ColorFormat::A8R8G8B8;
        case Format::LIN_X8R8G8B8:
            return nv2a::ColorFormat::X8R8G8B8_Z8R8G8B8;
        default:
            return nv2a::ColorFormat::None;
        }
    }

    /// Maps a title depth format to the NV2A zeta representation. Floating-point depth renders as fixed-point for
    /// now.
    ///
    /// @param format XDK format, swizzled or linear.
    /// @return The zeta format, or None for a color or unsupported format.
    constexpr nv2a::ZetaFormat ZetaSurfaceFormat(Format format) noexcept
    {
        switch (LinearFormat(format))
        {
        case Format::LIN_D16:
        case Format::LIN_F16:
            return nv2a::ZetaFormat::Z16;
        case Format::LIN_D24S8:
        case Format::LIN_F24S8:
            return nv2a::ZetaFormat::Z24S8;
        default:
            return nv2a::ZetaFormat::None;
        }
    }
}
