#pragma once

#include <runner/Export.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

/// @file
/// NV2A texture formats converted to BGRA8 or passed to the renderer as compressed blocks.
namespace runner::nv2a
{
    /// Physical arrangement of a texture level in title memory.
    enum class TextureLayout : std::uint8_t
    {
        /// Power-of-two dimensions with texels in Morton order and optional mipmaps.
        Swizzled,
        /// Pitched rows of arbitrary dimensions addressed in texels, one level only.
        Linear,
        /// Rows of four by four DXT blocks with optional mipmaps.
        Compressed
    };

    /// Meaning and packing of source channels within a texel, pixel pair or compressed block.
    enum class TexelEncoding : std::uint8_t
    {
        Y8,       ///< Eight-bit luminance replicated into opaque RGB.
        AY8,      ///< One byte shared by all color channels and alpha.
        A8,       ///< Eight-bit alpha applied to white.
        A8Y8,     ///< Alpha in the high byte and luminance in the low byte.
        G8B8,     ///< Green and blue bytes also supplying alpha and red respectively.
        R8B8,     ///< Red and blue bytes also supplying alpha and green respectively.
        A1R5G5B5, ///< One alpha bit above three five-bit color channels.
        X1R5G5B5, ///< Opaque five-bit color channels with the top bit ignored.
        A4R4G4B4, ///< Four bits per channel with alpha in the top nibble.
        R5G6B5,   ///< Opaque RGB with six bits for green and five each for red and blue.
        A8R8G8B8, ///< Packed BGRA bytes in memory order.
        X8R8G8B8, ///< Packed BGR bytes with the last byte ignored and alpha forced opaque.
        A8B8G8R8, ///< Packed RGBA bytes in memory order.
        B8G8R8A8, ///< Packed ARGB bytes in memory order.
        R8G8B8A8, ///< Packed ABGR bytes in memory order.
        /// Eight-bit index into an A8R8G8B8 palette.
        I8,
        /// Two pixels sharing chroma in byte order Y0, Cb, Y1, Cr.
        YUY2,
        UYVY, ///< Two pixels sharing chroma in byte order Cb, Y0, Cr, Y1.
        DXT1, ///< Color blocks with optional one-bit transparency.
        DXT3, ///< Color blocks with explicit four-bit alpha per texel.
        DXT5  ///< Color blocks with interpolated alpha selected by three-bit indices.
    };

    /// Storage layout and conversion rules for one supported texture format.
    struct TextureFormatInfo
    {
        TextureLayout Layout;   ///< Source addressing scheme.
        TexelEncoding Encoding; ///< Channel or block decoder to apply.
        /// Byte size of one texel, one YUV pixel pair or one compressed block.
        std::uint32_t Bytes;
    };

    /// Decodes the color field of NV097_SET_TEXTURE_FORMAT.
    ///
    /// @param color Extracted color format number.
    /// @return Storage description, or no value for an unsupported code.
    RUNNER_API std::optional<TextureFormatInfo> GetTextureFormatInfo(std::uint32_t color) noexcept;

    /// Computes the tightly packed size of one level of one face, including every depth slice.
    ///
    /// @param info Source storage format.
    /// @param width Width in texels.
    /// @param height Height in texels.
    /// @param depth Number of slices.
    /// @return Byte count rounded up to whole compressed blocks or pixel pairs, excluding row and face alignment
    ///         padding.
    RUNNER_API std::size_t LevelBytes(const TextureFormatInfo& info, std::uint32_t width, std::uint32_t height, std::uint32_t depth) noexcept;

    /// Decodes one level into tightly packed rows of BGRA8 texels.
    ///
    /// A short swizzled level or compressed image leaves the output zeroed. For pitched data only complete rows
    /// are decoded. Missing indexed colors remain transparent.
    ///
    /// @param info Source format and layout.
    /// @param source Encoded title data including any row padding.
    /// @param width Width in texels, a power of two for swizzled data.
    /// @param height Height in texels, a power of two for swizzled data.
    /// @param depth Power-of-two slice count for a swizzled volume. Use one for a linear or compressed level.
    /// @param pitch Byte distance between linear rows, ignored for other layouts.
    /// @param palette A8R8G8B8 colors for indexed input, otherwise unused.
    /// @param out Replaced with one word per texel in slice, row and column order.
    RUNNER_API void DecodeLevel(const TextureFormatInfo& info, std::span<const std::byte> source, std::uint32_t width, std::uint32_t height, std::uint32_t depth, std::uint32_t pitch, std::span<const std::uint32_t> palette, std::vector<std::uint32_t>& out);

    /// Coordinate bit positions in the Morton index of a swizzled level.
    ///
    /// The texel offset is the sum of x, y and z after spreading each coordinate over its mask. Exposed for
    /// tests.
    struct SwizzleMasks
    {
        std::uint32_t X = 0; ///< Bit positions contributed by the column.
        std::uint32_t Y = 0; ///< Bit positions contributed by the row.
        std::uint32_t Z = 0; ///< Bit positions contributed by the depth slice.
    };

    /// Interleaves coordinate bits into disjoint masks for a swizzled mip level.
    ///
    /// @param width Power-of-two column count.
    /// @param height Power-of-two row count.
    /// @param depth Power-of-two slice count, one for 2D.
    /// @return Masks for a Morton index fitting in 32 bits.
    RUNNER_API SwizzleMasks GetSwizzleMasks(std::uint32_t width, std::uint32_t height, std::uint32_t depth) noexcept;
}
