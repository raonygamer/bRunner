#include <runner/nv2a/TextureCache.hpp>

#include <runner/Log.hpp>
#include <runner/nv2a/ContentHash.hpp>

#include <algorithm>
#include <bit>
#include <optional>
#include <utility>

namespace runner::nv2a
{
    namespace
    {
        /// Physical mapping base added to the contiguous palette offset.
        constexpr bjit::guest::Address PhysicalWindow = 0x80000000;
        /// Byte alignment of the start of each cube face.
        constexpr std::size_t CubeFaceAlignment = 128;
        /// Frames without a draw before an entry is evicted.
        constexpr std::uint64_t Lifetime = 600;

        /// Mixes one more value into a texture key or palette fingerprint.
        ///
        /// @param hash Hash accumulated so far.
        /// @param value Next field or palette color.
        /// @return Updated hash.
        std::uint64_t Mix(std::uint64_t hash, std::uint64_t value) noexcept
        {
            hash ^= value + 0x9E3779B97F4A7C15ull + (hash << 6) + (hash >> 2);
            return hash;
        }
    }

    std::size_t TextureCache::StageHash::operator()(const TextureStageState& stage) const noexcept
    {
        std::uint64_t hash = Mix(stage.Address, stage.Format);
        hash = Mix(hash, stage.Control1);
        hash = Mix(hash, stage.ImageRect);
        return static_cast<std::size_t>(Mix(hash, stage.Palette));
    }

    TextureCache::TextureCache(render::Renderer& hostRenderer, MemoryWatch& writeWatch) :
        renderer(hostRenderer),
        watch(writeWatch)
    {
    }

    TextureCache::~TextureCache()
    {
        for (const auto& [stage, entry] : entries)
        {
            if (entry.Result.Texture)
            {
                renderer.DestroyTexture(entry.Result.Texture);
            }
        }
    }

    std::optional<TextureCache::Shape> TextureCache::ShapeOf(const TextureStageState& stage)
    {
        const std::optional<TextureFormatInfo> info = GetTextureFormatInfo(stage.Format >> 8 & 0xFF);
        if (!info)
        {
            return std::nullopt;
        }
        const bool cube = stage.Format & 0x4;
        const std::uint32_t dimensions = stage.Format >> 4 & 0xF;
        Shape shape{
            .Info = *info,
            .Type = stage.GetType(),
            .Width = 1u << (stage.Format >> 20 & 0xF),
            .Height = 1u << (stage.Format >> 24 & 0xF),
            .Depth = dimensions == 3 ? 1u << (stage.Format >> 28 & 0xF) : 1u,
            .Levels = std::max(stage.Format >> 16 & 0xF, 1u),
            .Faces = cube ? 6u : 1u,
            .Pitch = 0,
            .FaceBytes = 0,
            .TotalBytes = 0,
        };
        if (info->Layout == TextureLayout::Linear)
        {
            shape.Width = stage.ImageRect >> 16;
            shape.Height = stage.ImageRect & 0xFFFF;
            shape.Levels = 1;
            shape.Pitch = stage.Control1 >> 16;
            if (shape.Type != render::TextureType::Texture2D || shape.Width == 0 || shape.Height == 0 || shape.Pitch == 0)
            {
                return std::nullopt;
            }
            shape.FaceBytes = std::size_t{ shape.Pitch } * shape.Height;
            shape.TotalBytes = shape.FaceBytes;
            return shape;
        }
        // Levels stop at 1 by 1.
        const std::uint32_t largest = std::max({ shape.Width, shape.Height, shape.Depth });
        shape.Levels = std::min(shape.Levels, static_cast<std::uint32_t>(std::bit_width(largest)));
        for (std::uint32_t level = 0; level < shape.Levels; level++)
        {
            shape.FaceBytes += LevelBytes(*info, std::max(shape.Width >> level, 1u), std::max(shape.Height >> level, 1u), std::max(shape.Depth >> level, 1u));
        }
        if (cube)
        {
            shape.FaceBytes = (shape.FaceBytes + CubeFaceAlignment - 1) / CubeFaceAlignment * CubeFaceAlignment;
        }
        shape.TotalBytes = shape.FaceBytes * shape.Faces;
        return shape;
    }

    bool TextureCache::AddProvider(TextureProvider& provider)
    {
        std::lock_guard lock(providerMutex);
        if (providerSource)
            return false;
        ++providerID;
        providerSource = &provider;
        Invalidate();
        return true;
    }

    void TextureCache::RemoveProvider(TextureProvider& provider)
    {
        std::lock_guard lock(providerMutex);
        if (providerSource == &provider)
        {
            providerSource = nullptr;
            Invalidate();
        }
    }

    void TextureCache::Invalidate() noexcept
    {
        revision.fetch_add(1, std::memory_order_release);
    }

    std::uint64_t TextureCache::Fingerprint(std::span<const std::byte> bytes, std::span<const std::uint32_t> colors) noexcept
    {
        auto hash = nv2a::HashContents(bytes.data(), bytes.size());
        for (const auto color : colors)
            hash = Mix(hash, color);
        return hash;
    }

    std::uint64_t TextureCache::HashContents(const TextureStageState& stage, const Shape& shape) const
    {
        std::span<const std::uint32_t> colors;
        if (shape.Info.Encoding == TexelEncoding::I8)
        {
            colors = { bjit::guest::ToPointer<const std::uint32_t>(PhysicalWindow + (stage.Palette & ~0x3Fu)), 256u >> (stage.Palette >> 2 & 3) };
        }
        return Fingerprint({ bjit::guest::ToPointer<const std::byte>(stage.Address), shape.TotalBytes }, colors);
    }

    bool TextureCache::Supply(Entry& entry, std::uint32_t format, bool changed)
    {
        std::uint64_t current = 0;
        TextureChoice choice;
        {
            std::lock_guard lock(providerMutex);
            if (!changed && entry.Provider == providerID)
                current = entry.Override;
            entry.Provider = providerID;
            if (providerSource)
                choice = providerSource->Resolve(format, entry.ContentHash, current);
        }
        if (choice.ID == 0)
            return false;
        if (choice.ID == current)
            return true;
        if (!choice.Image)
            return false;
        const auto& image = *choice.Image;
        const auto width = image.Size.Width;
        const auto height = image.Size.Height;
        if (!width || !height || width > 16384 || height > 16384 || !image.Levels || std::cmp_greater(image.Levels, std::bit_width(std::max(width, height))))
            return false;
        const bool compressed = render::IsBlockCompressed(image.PixelFormat);
        if (compressed ? !renderer.GetCapabilities().BlockCompression : image.PixelFormat != render::Format::BGRA8)
            return false;
        const auto blocks = [compressed](std::uint32_t extent)
        {
            return compressed ? (extent + 3) / 4 : std::max(extent, 1u);
        };
        const auto pitchOf = [&](std::uint32_t level)
        {
            if (!compressed)
                return std::max(width >> level, 1u);
            return blocks(std::max(width >> level, 1u)) * (image.PixelFormat == render::Format::BC1 ? 2u : 4u);
        };
        const auto lengthOf = [&](std::uint32_t level)
        {
            return pitchOf(level) * blocks(std::max(height >> level, 1u));
        };
        std::size_t count = 0;
        for (std::uint32_t i = 0; i < image.Levels; ++i)
            count += lengthOf(i);
        if (image.Pixels.size() != count)
            return false;
        const auto texture = renderer.CreateTexture({ .Type = render::TextureType::Texture2D, .Size = image.Size, .Depth = 1, .Levels = image.Levels, .PixelFormat = image.PixelFormat });
        if (!texture)
            return false;
        auto pixels = std::span(image.Pixels);
        for (std::uint32_t i = 0; i < image.Levels; ++i)
        {
            const auto pitch = pitchOf(i);
            const auto size = lengthOf(i);
            renderer.UpdateTexture(texture, i, 0, std::as_bytes(pixels.first(size)), pitch * 4);
            pixels = pixels.subspan(size);
        }
        if (entry.Result.Texture)
            renderer.DestroyTexture(entry.Result.Texture);
        entry.Override = choice.ID;
        entry.Result = { .Texture = texture, .Type = render::TextureType::Texture2D, .Kind = shader::nv2a::TextureKind::Normalized2D, .Size = image.Size, .OverrideLevels = image.Levels };
        return true;
    }

    bool TextureCache::IsChanged(const TextureStageState& stage, const Shape& shape, Entry& entry)
    {
        bool changed = watch.IsChanged(stage.Address, shape.TotalBytes, entry.Texels);
        if (shape.Info.Encoding == TexelEncoding::I8)
        {
            changed |= watch.IsChanged(PhysicalWindow + (stage.Palette & ~0x3Fu), (256u >> (stage.Palette >> 2 & 3)) * 4, entry.Palette);
        }
        return changed;
    }

    void TextureCache::Upload(const TextureStageState& stage, const Shape& shape, render::TextureHandle texture)
    {
        const auto* base = bjit::guest::ToPointer<const std::byte>(stage.Address);
        const bool passThrough = shape.Info.Layout == TextureLayout::Compressed && renderer.GetCapabilities().BlockCompression;
        palette.clear();
        if (shape.Info.Encoding == TexelEncoding::I8)
        {
            const auto* paletteColors = bjit::guest::ToPointer<const std::uint32_t>(PhysicalWindow + (stage.Palette & ~0x3Fu));
            palette.assign(paletteColors, paletteColors + (256u >> (stage.Palette >> 2 & 3)));
        }
        for (std::uint32_t face = 0; face < shape.Faces; face++)
        {
            std::size_t offset = face * shape.FaceBytes;
            for (std::uint32_t level = 0; level < shape.Levels; level++)
            {
                const std::uint32_t width = std::max(shape.Width >> level, 1u);
                const std::uint32_t height = std::max(shape.Height >> level, 1u);
                const std::uint32_t depth = std::max(shape.Depth >> level, 1u);
                const std::size_t bytes = shape.Info.Layout == TextureLayout::Linear ? shape.FaceBytes : LevelBytes(shape.Info, width, height, depth);
                const std::span<const std::byte> source(base + offset, bytes);
                if (passThrough)
                {
                    renderer.UpdateTexture(texture, level, face, source, (width + 3) / 4 * shape.Info.Bytes);
                }
                else
                {
                    DecodeLevel(shape.Info, source, width, height, depth, shape.Pitch, palette, decoded);
                    renderer.UpdateTexture(texture, level, face, std::as_bytes(std::span(decoded)), width * 4);
                }
                offset += bytes;
            }
        }
    }

    std::optional<std::uint64_t> TextureCache::FindFingerprint(const TextureStageState& stage) const noexcept
    {
        const auto entry = entries.find(stage);
        if (entry == entries.end() || !entry->second.Result.Texture)
            return std::nullopt;
        return entry->second.ContentHash;
    }

    CachedTexture TextureCache::Texture(const TextureStageState& stage, std::uint64_t frame)
    {
        auto [it, inserted] = entries.try_emplace(stage);
        Entry& entry = it->second;
        entry.UsedFrame = frame;
        if (!inserted && (entry.CheckedFrame == frame || !entry.Result.Texture))
        {
            return entry.Result;
        }
        entry.CheckedFrame = frame;
        const std::optional<Shape> shape = ShapeOf(stage);
        if (!shape)
        {
            if (inserted)
            {
                LogLine("nv2a: unsupported texture format {:#x} at {:#010x}", stage.Format >> 8 & 0xFF, stage.Address);
            }
            return entry.Result;
        }
        // The contents decide, read only where the watch saw the memory change: titles
        // write what was there.
        bool changed = inserted;
        if (IsChanged(stage, *shape, entry) || inserted)
        {
            const auto hash = HashContents(stage, *shape);
            changed |= hash != entry.ContentHash;
            entry.ContentHash = hash;
        }
        const auto observed = revision.load(std::memory_order_acquire);
        if (!changed && entry.Revision == observed)
            return entry.Result;
        entry.Revision = observed;
        if (observed && shape->Type == render::TextureType::Texture2D && shape->Info.Layout != TextureLayout::Linear && Supply(entry, stage.Format, changed))
            return entry.Result;
        if (entry.Override)
        {
            renderer.DestroyTexture(entry.Result.Texture);
            entry.Override = 0;
            inserted = true;
        }
        else if (!changed)
        {
            return entry.Result;
        }
        if (inserted)
        {
            const bool passThrough = shape->Info.Layout == TextureLayout::Compressed && renderer.GetCapabilities().BlockCompression;
            render::Format format = render::Format::BGRA8;
            if (passThrough)
            {
                if (shape->Info.Encoding == TexelEncoding::DXT1)
                {
                    format = render::Format::BC1;
                }
                else
                {
                    format = shape->Info.Encoding == TexelEncoding::DXT3 ? render::Format::BC2 : render::Format::BC3;
                }
            }
            entry.Result = {
                .Texture = renderer.CreateTexture({
                    .Type = shape->Type,
                    .Size = { shape->Width, shape->Height },
                    .Depth = shape->Depth,
                    .Levels = shape->Levels,
                    .PixelFormat = format,
                    .TitleAddress = stage.Address,
                }),
                .Type = shape->Type,
                .Kind = stage.GetKind(shape->Info.Layout == TextureLayout::Linear),
                .Size = { shape->Width, shape->Height },
            };
        }
        if (entry.Result.Texture)
        {
            Upload(stage, *shape, entry.Result.Texture);
        }
        return entry.Result;
    }

    void TextureCache::Sweep(std::uint64_t frame)
    {
        std::erase_if(entries, [&](const auto& item)
        {
            const Entry& entry = item.second;
            if (frame - entry.UsedFrame < Lifetime)
            {
                return false;
            }
            if (entry.Result.Texture)
            {
                renderer.DestroyTexture(entry.Result.Texture);
            }
            return true;
        });
    }
}
