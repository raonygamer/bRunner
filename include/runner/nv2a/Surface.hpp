#pragma once

#include <bjit/guest/Memory.hpp>

#include <cstdint>

namespace runner::nv2a
{
    /// Color formats encoded by NV097_SET_SURFACE_FORMAT, with Z and O specifying zero or one for unused bits.
    enum class ColorFormat : std::uint8_t
    {
        None = 0,                  ///< No attachment of this kind.
        X1R5G5B5_Z1R5G5B5 = 1,     ///< Five bits per color channel with the high bit cleared.
        X1R5G5B5_O1R5G5B5 = 2,     ///< Five bits per color channel with the high bit set.
        R5G6B5 = 3,                ///< Five red, six green and five blue bits.
        X8R8G8B8_Z8R8G8B8 = 4,     ///< Eight bits per color channel with the high byte cleared.
        X8R8G8B8_O8R8G8B8 = 5,     ///< Eight bits per color channel with the high byte set to all ones.
        X1A7R8G8B8_Z1A7R8G8B8 = 6, ///< Seven alpha bits over 24-bit RGB with the high bit cleared.
        X1A7R8G8B8_O1A7R8G8B8 = 7, ///< Seven alpha bits over 24-bit RGB with the high bit set.
        A8R8G8B8 = 8,              ///< Eight bits each for alpha, red, green and blue.
        B8 = 9,                    ///< One eight-bit blue channel.
        G8B8 = 10                  ///< Green and blue channels of eight bits each.
    };

    /// Depth and stencil formats of the Kelvin zeta surface.
    enum class ZetaFormat : std::uint8_t
    {
        None = 0, ///< No attachment of this kind.
        Z16 = 1,  ///< Sixteen-bit depth without stencil.
        Z24S8 = 2 ///< Twenty-four depth bits and eight stencil bits.
    };

    /// Title memory layout of a renderable surface.
    struct SurfaceMemory
    {
        bjit::guest::Address Address = 0; ///< Start address of the surface in title memory.
        std::uint32_t Pitch = 0;          ///< Byte distance between successive rows.
        std::uint32_t Width = 0;          ///< Width in title pixels before render scaling.
        std::uint32_t Height = 0;         ///< Height in title pixels before render scaling.

        /// Compares the memory layouts.
        ///
        /// @return True for the same address, pitch and dimensions.
        friend bool operator==(const SurfaceMemory&, const SurfaceMemory&) = default;
    };

    /// Color attachment described in title coordinates and format.
    struct ColorSurface
    {
        SurfaceMemory Memory;                   ///< Location and dimensions of the color buffer.
        ColorFormat Format = ColorFormat::None; ///< Pixel layout or None without a color attachment.

        /// Compares two color attachments.
        ///
        /// @return True for identical memory layouts and color formats.
        friend bool operator==(const ColorSurface&, const ColorSurface&) = default;
    };

    /// Depth and optional stencil attachment described by the title.
    struct ZetaSurface
    {
        SurfaceMemory Memory;                 ///< Location and dimensions of the zeta buffer.
        ZetaFormat Format = ZetaFormat::None; ///< Depth and stencil packing or None without an attachment.

        /// Compares two zeta attachments.
        ///
        /// @return True for identical memory layouts and zeta formats.
        friend bool operator==(const ZetaSurface&, const ZetaSurface&) = default;
    };
}
