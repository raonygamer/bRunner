#pragma once

#include <runner/Export.hpp>

#include <runner/nv2a/MemoryWatch.hpp>
#include <runner/render/Renderer.hpp>

#include <bjit/guest/Memory.hpp>

#include <cstdint>
#include <optional>
#include <unordered_map>

namespace runner::nv2a
{
    // The renderer's copies of the vertex arrays draws read, kept in buffers while the title
    // memory under them is unchanged, so that draws bind them instead of streaming their
    // vertices into each frame.
    //
    // An array is copied once it has stayed unchanged into a later frame than its last
    // change; until then draws stream it. One that changes frame after frame stays streamed
    // for a while without being checked, so that tracking its writes costs nothing. Arrays
    // no draw has used for a while are destroyed.
    class RUNNER_API VertexCache
    {
    public:
        VertexCache(render::Renderer& hostRenderer, MemoryWatch& writeWatch);
        ~VertexCache();
        VertexCache(const VertexCache&) = delete;
        VertexCache& operator=(const VertexCache&) = delete;

        // A buffer holding the array that starts at array, as far as [address, address +
        // size), with the offset of address in it; none where the draw streams the range.
        std::optional<render::VertexBufferRange> Buffer(bjit::guest::Address array, bjit::guest::Address address, std::size_t size, std::uint64_t frame);

        // Destroys copies unused for a while; called once a frame.
        void Sweep(std::uint64_t frame);

    private:
        struct Entry
        {
            render::BufferHandle Buffer;
            // The bytes from the array's start the entry covers, and those its buffer holds.
            std::size_t Size = 0;
            std::size_t BufferSize = 0;
            // The covered memory as last compared.
            MemoryWatch::RangeState Memory;
            // Whether the buffer holds the memory as last compared.
            bool Current = false;
            std::uint64_t ChangedFrame = 0;
            // Frames in a row the memory changed in.
            std::uint32_t Changes = 0;
            // Streamed without checks until this frame.
            std::uint64_t StreamedUntil = 0;
            std::uint64_t UsedFrame = 0;
        };

        void Release(Entry& entry);

        render::Renderer& renderer;
        MemoryWatch& watch;
        std::unordered_map<bjit::guest::Address, Entry> entries;
        // Cleared when the renderer makes no buffers.
        bool buffers = true;
    };
}
