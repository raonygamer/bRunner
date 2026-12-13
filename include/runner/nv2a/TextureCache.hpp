#pragma once

#include <runner/Export.hpp>

#include <runner/nv2a/MemoryWatch.hpp>
#include <runner/nv2a/TextureFormat.hpp>
#include <runner/render/Renderer.hpp>
#include <runner/shader/nv2a/FragmentShaderTranslator.hpp>

#include <bjit/guest/Memory.hpp>

#include <cstdint>
#include <optional>
#include <unordered_map>
#include <vector>

namespace runner::nv2a
{
    // What a texture stage's methods say about its texture.
    struct TextureStageState
    {
        bjit::guest::Address Address = 0;
        // NV097_SET_TEXTURE_FORMAT, NV097_SET_TEXTURE_CONTROL1 (pitch in the high half),
        // NV097_SET_TEXTURE_IMAGE_RECT (width high, height low) and
        // NV097_SET_TEXTURE_PALETTE.
        std::uint32_t Format = 0;
        std::uint32_t Control1 = 0;
        std::uint32_t ImageRect = 0;
        std::uint32_t Palette = 0;

        /// Decodes the target selected by NV097_SET_TEXTURE_FORMAT.
        /// @return Cube for a cube map, Volume for three dimensions, or Texture2D.
        render::TextureType GetType() const noexcept
        {
            if (Format & 0x4)
            {
                return render::TextureType::Cube;
            }
            return (Format >> 4 & 0xF) == 3 ? render::TextureType::Volume : render::TextureType::Texture2D;
        }

        /// Selects the coordinates the fragment program uses for this stage.
        /// @param linear Whether 2D coordinates are measured in texels.
        /// @return The shader's sampler kind for cached textures and surface aliases.
        shader::nv2a::TextureKind GetKind(bool linear) const noexcept
        {
            using shader::nv2a::TextureKind;
            switch (GetType())
            {
            case render::TextureType::Cube:
                return TextureKind::Cube;
            case render::TextureType::Volume:
                return TextureKind::Volume;
            default:
                return linear ? TextureKind::Texel2D : TextureKind::Normalized2D;
            }
        }

        friend bool operator==(const TextureStageState&, const TextureStageState&) = default;
    };

    struct CachedTexture
    {
        render::TextureHandle Texture;
        render::TextureType Type = render::TextureType::Texture2D;
        shader::nv2a::TextureKind Kind = shader::nv2a::TextureKind::None;
        render::Extent Size;
    };

    // The renderer's copies of the title's textures, made when a draw first samples one
    // and made again when the title memory under it changes, which is checked at most once
    // a frame: by its contents, where the watch saw it change or cannot tell.
    // Textures no draw has used for a while are destroyed.
    class RUNNER_API TextureCache
    {
    public:
        TextureCache(render::Renderer& hostRenderer, MemoryWatch& writeWatch);
        ~TextureCache();
        TextureCache(const TextureCache&) = delete;
        TextureCache& operator=(const TextureCache&) = delete;

        // The texture a stage samples, or one with no Texture where its format is not
        // supported.
        CachedTexture Texture(const TextureStageState& stage, std::uint64_t frame);

        // Destroys textures unused for a while; called once a frame.
        void Sweep(std::uint64_t frame);

    private:
        struct RUNNER_API StageHash
        {
            std::size_t operator()(const TextureStageState& stage) const noexcept;
        };

        struct Entry
        {
            CachedTexture Result;
            // The texels' and palette's memory as last compared, and a hash of the contents,
            // which decides where the watch saw changes that may have left them alone.
            MemoryWatch::RangeState Texels;
            MemoryWatch::RangeState Palette;
            std::uint64_t ContentHash = 0;
            std::uint64_t CheckedFrame = ~std::uint64_t{ 0 };
            std::uint64_t UsedFrame = 0;
        };

        // The texture's shape, from its format.
        struct Shape
        {
            TextureFormatInfo Info;
            render::TextureType Type;
            std::uint32_t Width;
            std::uint32_t Height;
            std::uint32_t Depth;
            std::uint32_t Levels;
            std::uint32_t Faces;
            std::uint32_t Pitch;
            std::size_t FaceBytes;
            std::size_t TotalBytes;
        };

        static std::optional<Shape> ShapeOf(const TextureStageState& stage);
        std::uint64_t HashContents(const TextureStageState& stage, const Shape& shape) const;
        // Whether the watch saw the texels or palette change since last asked; always
        // without tracking.
        bool IsChanged(const TextureStageState& stage, const Shape& shape, Entry& entry);
        void Upload(const TextureStageState& stage, const Shape& shape, render::TextureHandle texture);

        render::Renderer& renderer;
        MemoryWatch& watch;
        std::unordered_map<TextureStageState, Entry, StageHash> entries;
        std::vector<std::uint32_t> decoded;
        std::vector<std::uint32_t> palette;
    };
}
