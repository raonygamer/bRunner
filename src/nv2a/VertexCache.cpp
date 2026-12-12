#include <runner/nv2a/VertexCache.hpp>

#include <algorithm>
#include <span>

namespace runner::nv2a
{
    namespace
    {
        // Frames in a row an array changes in before it is streamed without checks, and for
        // how many frames.
        constexpr std::uint32_t VolatileChanges = 3;
        constexpr std::uint64_t StreamedFrames = 120;
        // Frames a copy stays without being drawn with.
        constexpr std::uint64_t Lifetime = 600;
    }

    VertexCache::VertexCache(render::Renderer& renderer, MemoryWatch& watch) :
        m_Renderer(renderer),
        m_Watch(watch)
    {
    }

    VertexCache::~VertexCache()
    {
        for (auto& [array, entry] : m_Entries)
        {
            release(entry);
        }
    }

    void VertexCache::release(Entry& entry)
    {
        if (entry.Buffer)
        {
            m_Renderer.destroyBuffer(entry.Buffer);
            entry.Buffer = {};
            entry.BufferSize = 0;
        }
        entry.Current = false;
    }

    std::optional<render::VertexBufferRange> VertexCache::buffer(bjit::guest::Address array, bjit::guest::Address address, std::size_t size, std::uint64_t frame)
    {
        // Without tracking, checking an array would cost what streaming it does.
        if (!m_Watch.tracking() || !m_Buffers || address < array)
        {
            return std::nullopt;
        }
        Entry& entry = m_Entries[array];
        entry.UsedFrame = frame;
        if (frame < entry.StreamedUntil)
        {
            return std::nullopt;
        }
        const std::size_t extent = address - array + size;
        const std::size_t covered = std::max(entry.Size, extent);
        if (covered != entry.Size)
        {
            entry.Memory = {};
        }
        if (m_Watch.changed(array, covered, entry.Memory) || covered != entry.Size)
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
                release(entry);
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
                release(entry);
                entry.Buffer = m_Renderer.createBuffer(entry.Size);
                if (!entry.Buffer)
                {
                    m_Buffers = false;
                    return std::nullopt;
                }
                entry.BufferSize = entry.Size;
            }
            m_Renderer.updateBuffer(entry.Buffer, 0, std::span(bjit::guest::ToPointer<const std::byte>(array), entry.Size));
            entry.Current = true;
        }
        return render::VertexBufferRange{ entry.Buffer, address - array };
    }

    void VertexCache::sweep(std::uint64_t frame)
    {
        std::erase_if(m_Entries, [&](auto& item)
        {
            Entry& entry = item.second;
            if (frame - entry.UsedFrame < Lifetime)
            {
                return false;
            }
            release(entry);
            return true;
        });
    }
}
