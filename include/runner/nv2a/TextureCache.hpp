#pragma once

#include <runner/Export.hpp>

#include <runner/nv2a/Kelvin.hpp>
#include <runner/nv2a/MemoryWatch.hpp>
#include <runner/nv2a/TextureFormat.hpp>
#include <runner/render/Renderer.hpp>
#include <runner/shader/nv2a/FragmentShaderTranslator.hpp>

#include <bjit/guest/Memory.hpp>

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <vector>

namespace runner::nv2a
{
    /// Texture identity and layout derived from one stage's Kelvin methods.
    struct TextureStageState
    {
        bjit::guest::Address Address = 0; ///< First byte of texels in the physical title mapping.
        /// NV097_SET_TEXTURE_FORMAT including type, encoding, mip count and dimensions.
        std::uint32_t Format = 0;
        std::uint32_t Control1 = 0;  ///< NV097_SET_TEXTURE_CONTROL1 with the linear row pitch in the high half.
        std::uint32_t ImageRect = 0; ///< NV097_SET_TEXTURE_IMAGE_RECT with width high and height low.
        std::uint32_t Palette = 0;   ///< NV097_SET_TEXTURE_PALETTE holding the palette offset and entry count selector.

        /// @param registers Current draw state.
        /// @param stage Bound texture stage index.
        /// @return The texture cache key for this stage.
        static TextureStageState Capture(const Kelvin& registers, std::uint32_t stage) noexcept
        {
            using namespace kelvin;
            const auto base = stage * TextureStride;
            return {
                .Address = MemoryWatch::PhysicalWindow + (registers.Value(SetTextureOffset + base) & 0x7FFFFFFF),
                .Format = registers.Value(SetTextureFormat + base),
                .Control1 = registers.Value(SetTextureControl1 + base),
                .ImageRect = registers.Value(SetTextureImageRect + base),
                .Palette = registers.Value(SetTexturePalette + base),
            };
        }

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

        /// Compares the address and texture-defining methods.
        ///
        /// @return True when both stages select the same cache entry.
        friend bool operator==(const TextureStageState&, const TextureStageState&) = default;
    };

    /// Renderer texture and sampling metadata borrowed from a texture cache entry.
    struct CachedTexture
    {
        render::TextureHandle Texture;                             ///< Handle valid while the entry is resident, empty on failure.
        render::TextureType Type = render::TextureType::Texture2D; ///< Renderer binding dimension.
        /// Coordinate interpretation used by the fragment shader.
        shader::nv2a::TextureKind Kind = shader::nv2a::TextureKind::None;
        render::Extent Size;              ///< Width and height of the base level in texels.
        std::uint32_t OverrideLevels = 0; ///< Supplied mip count, zero for a native texture.
    };

    /// A 2D image supplied in place of a normalized title texture.
    struct TextureImage
    {
        render::Extent Size;                                ///< Base level in texels.
        std::uint32_t Levels = 1;                           ///< Consecutive mip levels starting at the base.
        std::vector<std::uint32_t> Pixels;                  ///< Tightly packed words in decreasing level order.
        render::Format PixelFormat = render::Format::BGRA8; ///< BGRA8 or a supported block format.
    };

    /// Result for a sampled texture at one content revision.
    struct TextureChoice
    {
        std::uint64_t ID = 0;                      ///< Zero selects the original. A new ID requests a new upload.
        std::shared_ptr<const TextureImage> Image; ///< Required only when changing to a new nonzero ID.
    };

    /// Supplies content to the NV2A texture cache independently of the renderer backend.
    class TextureProvider
    {
    public:
        /// Resolves a new or invalidated normalized 2D image on the GPU thread.
        ///
        /// @param format Kelvin texture format word.
        /// @param hash Fingerprint from TextureCache::Fingerprint.
        /// @param current ID of the active replacement for this content, or zero.
        /// @return Original, unchanged ID, or a new image. Invalidate after asynchronous work completes.
        /// @note No file access, waiting for work, or changing providers inside this callback.
        virtual TextureChoice Resolve(std::uint32_t format, std::uint64_t hash, std::uint64_t current) noexcept = 0;

    protected:
        /// The registering module owns the provider.
        ~TextureProvider() = default;
    };

    /// Caches renderer copies when draws first sample title textures and releases unused copies.
    ///
    /// The first lookup per frame checks for possible texel or palette writes. A content hash confirms changes
    /// before upload, including when the host cannot track writes.
    ///
    /// @note Serialize access on the GPU thread with the shared memory watch.
    class RUNNER_API TextureCache
    {
    public:
        /// Starts an empty texture cache.
        ///
        /// @param hostRenderer Renderer kept alive through cache destruction.
        /// @param writeWatch Shared write observer that outlives the cache.
        TextureCache(render::Renderer& hostRenderer, MemoryWatch& writeWatch);
        /// Releases every resident texture through the renderer.
        ~TextureCache();
        /// Keeps one owner for each cached texture.
        TextureCache(const TextureCache&) = delete;
        /// Prevents overwriting active renderer resources.
        TextureCache& operator=(const TextureCache&) = delete;

        /// Adds a provider for normalized 2D textures.
        ///
        /// @param provider Source that must live until RemoveProvider returns.
        /// @return False if another source is installed.
        bool AddProvider(TextureProvider& provider);

        /// Withdraws a source and waits for any in-flight use.
        ///
        /// @param provider Previously registered source.
        void RemoveProvider(TextureProvider& provider);

        /// Requests another lookup on next use, without invalidating content hashes.
        void Invalidate() noexcept;

        /// Computes the same fingerprint as the renderer without a guest mapping.
        ///
        /// @param bytes Encoded mip chain.
        /// @param colors Palette in native order, empty for nonindexed images.
        /// @return Content fingerprint, independent of the title address.
        static std::uint64_t Fingerprint(std::span<const std::byte> bytes, std::span<const std::uint32_t> colors) noexcept;

        /// Retrieves or uploads the stage's texture and marks it in use this frame.
        ///
        /// @param stage Stage words and address of readable title texture data.
        /// @param frame Current monotonically increasing frame number.
        /// @return Borrowed sampling data with an empty handle for unsupported formats, invalid layouts or
        ///         creation failure. Failures remain cached until eviction.
        CachedTexture Texture(const TextureStageState& stage, std::uint64_t frame);

        /// Inspect the original image without uploading, reading memory or extending residency.
        /// @param stage Stage state of a recorded draw, queried on the GPU thread.
        /// @return Last bound source fingerprint including for replacement images, empty for an unbound stage.
        std::optional<std::uint64_t> FindFingerprint(const TextureStageState& stage) const noexcept;

        /// Evicts entries that reached the inactivity limit.
        ///
        /// @param frame Current frame number, supplied once per frame.
        void Sweep(std::uint64_t frame);

    private:
        /// Hash function for the texture identity and source layout.
        struct RUNNER_API StageHash
        {
            /// Combines all stage fields used for equality.
            ///
            /// @param stage Texture key from the draw.
            /// @return Hash for cache lookup, independent of source content.
            std::size_t operator()(const TextureStageState& stage) const noexcept;
        };

        /// Renderer resource and observations of its title memory.
        struct Entry
        {
            std::uint64_t Revision = 0; ///< Last source revision observed for this content.
            std::uint64_t Provider = 0; ///< Registration owning the active ID.
            std::uint64_t Override = 0; ///< Active replacement, zero when sampling the title.
            CachedTexture Result;       ///< Sampling metadata retained even when creation fails.
            /// Write observations for the texture data across all faces and levels.
            MemoryWatch::RangeState Texels;
            MemoryWatch::RangeState Palette;                  ///< Independent write history for the indexed color table.
            std::uint64_t ContentHash = 0;                    ///< Last hash of the texels and any palette, used to detect redundant writes.
            std::uint64_t CheckedFrame = ~std::uint64_t{ 0 }; ///< Last frame that checked for changed content.
            std::uint64_t UsedFrame = 0;                      ///< Last frame in which a draw requested the texture.
        };

        /// Source memory layout and renderer dimensions computed from a stage key.
        struct Shape
        {
            TextureFormatInfo Info;   ///< Supported format description.
            render::TextureType Type; ///< Renderer texture type selected by dimensionality and the cube flag.
            std::uint32_t Width;      ///< Width of the largest level in texels.
            std::uint32_t Height;     ///< Height of the largest level in texels.
            std::uint32_t Depth;      ///< Number of depth slices at the largest level.
            std::uint32_t Levels;     ///< Level count limited by the largest dimension, one for linear textures.
            std::uint32_t Faces;      ///< Six for a cube map and one for other textures.
            std::uint32_t Pitch;      ///< Linear row pitch in bytes, zero for other layouts.
            std::size_t FaceBytes;    ///< Byte extent of one mip chain including cube face alignment.
            std::size_t TotalBytes;   ///< Byte range covering every face and its padding.
        };

        /// Determines upload dimensions and the byte range to observe.
        ///
        /// @param stage Texture method values for this stage.
        /// @return No value for unknown formats or a linear texture without nonzero 2D dimensions and pitch,
        ///         otherwise the decoded shape.
        static std::optional<Shape> ShapeOf(const TextureStageState& stage);
        /// Fingerprints the full allocation including an indexed texture's palette.
        ///
        /// @param stage Addresses of the texture and any palette in readable title memory.
        /// @param shape Layout derived from these stage words.
        /// @return Combined content hash used to confirm a write changed the data.
        std::uint64_t HashContents(const TextureStageState& stage, const Shape& shape) const;
        /// Updates the entry's observations of both texels and any palette.
        ///
        /// @param stage Source addresses and palette description.
        /// @param shape Byte ranges determined from the stage.
        /// @param entry Cache record receiving the current observations.
        /// @return True when contents may have changed, including unavailable tracking.
        bool IsChanged(const TextureStageState& stage, const Shape& shape, Entry& entry);
        /// Uploads every face and level, preserving compressed blocks when supported and decoding to BGRA8
        /// otherwise.
        ///
        /// @param stage Title source and optional palette.
        /// @param shape Level, face and alignment information for this upload.
        /// @param texture Existing renderer destination matching the layout.
        void Upload(const TextureStageState& stage, const Shape& shape, render::TextureHandle texture);

        /// Attempts a new provider upload, preserving an unchanged selection.
        ///
        /// @param entry Resident cache record.
        /// @param format Kelvin format word.
        /// @param changed Whether the title content changed.
        /// @return True when the provider handled this request.
        bool Supply(Entry& entry, std::uint32_t format, bool changed);

        std::mutex providerMutex;                  ///< Serializes registration and source callbacks.
        std::uint64_t providerID = 0;              ///< Monotonic registration number under providerMutex.
        TextureProvider* providerSource = nullptr; ///< Borrowed until RemoveProvider.
        std::atomic<std::uint64_t> revision = 0;   ///< Published lookup invalidations.
        render::Renderer& renderer;                ///< Borrowed renderer owning the uploaded resources.
        MemoryWatch& watch;                        ///< Shared tracker of writes to title memory.
        /// Texture identity mapped to its resident copy and observation history.
        std::unordered_map<TextureStageState, Entry, StageHash> entries;
        std::vector<std::uint32_t> decoded; ///< Reusable BGRA8 staging words for one decoded level.
        std::vector<std::uint32_t> palette; ///< Palette staged once per indexed texture upload.
    };
}
