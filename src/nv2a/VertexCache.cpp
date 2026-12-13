#include <runner/nv2a/VertexCache.hpp>

#include <algorithm>
#include <span>

namespace runner::nv2a
{
    namespace
    {
        /// Number of consecutive changed frames that trigger forced streaming.
        constexpr std::uint32_t VolatileChanges = 3;
        /// Duration in frames of the interval without write checks.
        constexpr std::uint64_t StreamedFrames = 120;
        /// Inactive frames before a vertex array entry is released.
        constexpr std::uint64_t Lifetime = 600;
    }

    VertexCache::VertexCache(render::Renderer& hostRenderer, MemoryWatch& writeWatch) :
        renderer(hostRenderer),
        watch(writeWatch)
    {
    }

    VertexCache::~VertexCache()
    {
        for (auto& [array, entry] : entries)
        {
            Release(entry);
        }
    }

    void VertexCache::Release(Entry& entry)
    {
        if (entry.Buffer)
        {
            renderer.DestroyBuffer(entry.Buffer);
            entry.Buffer = {};
            entry.BufferSize = 0;
        }
        entry.Current = false;
    }

    std::optional<render::VertexBufferRange> VertexCache::Buffer(bjit::guest::Address array, bjit::guest::Address address, std::size_t size, std::uint64_t frame)
    {
        // Without tracking, checking an array would cost what streaming it does.
        if (!watch.IsTracking() || !buffers || address < array)
        {
            return std::nullopt;
        }
        Entry& entry = entries[array];
        entry.UsedFrame = frame;
        if (frame < entry.StreamedUntil)
        {
            return std::nullopt;
        }
        const std::size_t extent = address - array + size;
        const std::size_t covered = std::max(entry.Size, extent);
        if (watch.IsChanged(array, covered, entry.Memory))
        {
            // Counted once a frame, in a row.
            if (entry.ChangedFrame != frame)
            {
                entry.Changes = entry.ChangedFrame + 1 == frame ? entry.Changes + 1 : 1;
                entry.ChangedFrame = frame;
            }
            entry.Size = covered;
            entry.Current = false;
            if (entry.Changes >= VolatileChanges)
            {
                // Not checked meanwhile, so that its pages stay writable without faults.
                Release(entry);
                entry.StreamedUntil = frame + StreamedFrames;
                entry.Changes = 0;
            }
            return std::nullopt;
        }
        if (!entry.Current)
        {
            // Unchanged since an earlier frame: copied, once.
            if (entry.ChangedFrame == frame)
            {
                return std::nullopt;
            }
            if (entry.BufferSize < entry.Size)
            {
                Release(entry);
                entry.Buffer = renderer.CreateBuffer(entry.Size);
                if (!entry.Buffer)
                {
                    buffers = false;
                    return std::nullopt;
                }
                entry.BufferSize = entry.Size;
            }
            renderer.UpdateBuffer(entry.Buffer, 0, std::span(bjit::guest::ToPointer<const std::byte>(array), entry.Size));
            entry.Current = true;
        }
        return render::VertexBufferRange{ entry.Buffer, address - array };
    }

    void VertexCache::Sweep(std::uint64_t frame)
    {
        std::erase_if(entries, [&](auto& item)
        {
            Entry& entry = item.second;
            if (frame - entry.UsedFrame < Lifetime)
            {
                return false;
            }
            Release(entry);
            return true;
        });
    }
}
