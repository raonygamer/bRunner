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
    /// Keeps renderer buffers for stable vertex arrays to avoid streaming their contents every frame.
    ///
    /// An array qualifies after remaining unchanged into a later frame. Repeated changes temporarily bypass write
    /// checks and force streaming. Unused entries expire after a period of inactivity.
    class RUNNER_API VertexCache
    {
    public:
        /// Starts with no copied vertex arrays.
        ///
        /// @param hostRenderer Renderer that owns buffers and outlives this cache.
        /// @param writeWatch Serialized write tracker that outlives this cache.
        VertexCache(render::Renderer& hostRenderer, MemoryWatch& writeWatch);
        /// Releases every renderer buffer retained by the cache.
        ~VertexCache();
        /// Keeps a single owner for cached vertex buffers.
        VertexCache(const VertexCache&) = delete;
        /// Prevents overwriting an active buffer cache.
        VertexCache& operator=(const VertexCache&) = delete;

        /// Obtains a stable copy of the array through the end of a requested byte range.
        ///
        /// @note Use the returned buffer for this draw. Later checks can replace it, and sweeping can release it.
        /// @param array Title address at the start of the array.
        /// @param address First byte the draw needs.
        /// @param size Number of bytes from the requested address.
        /// @param frame Current frame number for stability and eviction decisions.
        /// @return Buffer and byte offset, or no value to stream the range when tracking or allocation is
        ///         unavailable, the address precedes the array or the array is still changing.
        std::optional<render::VertexBufferRange> Buffer(bjit::guest::Address array, bjit::guest::Address address, std::size_t size, std::uint64_t frame);

        /// Releases entries that reached the inactivity limit.
        ///
        /// @param frame Current monotonically increasing frame number, supplied once per frame.
        void Sweep(std::uint64_t frame);

    private:
        /// Copy and change history for one vertex array base address.
        struct Entry
        {
            render::BufferHandle Buffer; ///< Renderer-owned copy, empty while no storage is allocated.
            /// Largest byte extent observed from the array base.
            std::size_t Size = 0;
            std::size_t BufferSize = 0; ///< Capacity of the current renderer buffer in bytes.
            /// Write observations for the full covered range.
            MemoryWatch::RangeState Memory;
            /// Whether the buffer matches the last observed memory.
            bool Current = false;
            std::uint64_t ChangedFrame = 0; ///< Most recent frame in which the source changed.
            /// Consecutive frames with changes, counted at most once per frame.
            std::uint32_t Changes = 0;
            /// First frame eligible for write checks after forced streaming.
            std::uint64_t StreamedUntil = 0;
            std::uint64_t UsedFrame = 0; ///< Last frame requesting this array, even if streamed.
        };

        /// Releases the buffer but retains the array's change history.
        ///
        /// @param entry Entry whose renderer storage is being retired.
        void Release(Entry& entry);

        render::Renderer& renderer; ///< Borrowed renderer allocating and updating stable copies.
        MemoryWatch& watch;         ///< Shared write tracker consulted for stable arrays.
        /// Array base addresses mapped to independent copy histories.
        std::unordered_map<bjit::guest::Address, Entry> entries;
        /// Cleared on buffer creation failure to stream all subsequent draws.
        bool buffers = true;
    };
}
