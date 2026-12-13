#pragma once

#include <runner/Export.hpp>

#include <cstddef>
#include <memory>
#include <span>
#include <vector>

/// Storage shared by work producers and their consumers.
namespace runner::support
{
    /// Copies data for deferred work without moving earlier allocations.
    ///
    /// @note Finish all readers before resetting the arena.
    class RUNNER_API ByteArena
    {
    public:
        /// Starts with no blocks allocated.
        ByteArena() = default;
        /// Transfers ownership of the outstanding copies.
        ByteArena(ByteArena&&) noexcept = default;
        /// Replaces this arena's storage with another arena's blocks.
        ///
        /// @return This arena after the transfer.
        ByteArena& operator=(ByteArena&&) noexcept = default;
        /// Prevents duplicating ownership of storage referenced by pending commands.
        ByteArena(const ByteArena&) = delete;
        /// Prevents duplicating ownership of storage referenced by pending commands.
        ByteArena& operator=(const ByteArena&) = delete;

        /// Saves a contiguous payload for a later command.
        ///
        /// @param bytes Source payload, borrowed only during this call.
        /// @return The 16-byte aligned copy valid until Reset, or an empty span for empty input.
        std::span<const std::byte> Copy(std::span<const std::byte> bytes);
        /// Invalidates outstanding spans and makes all blocks available for reuse.
        void Reset() noexcept;

        /// Measures storage consumed since Reset.
        ///
        /// @return Bytes reserved for copies including alignment padding.
        std::size_t GetUsed() const noexcept
        {
            return used;
        }

    private:
        /// Minimum allocation for a new block, increased to fit oversized payloads.
        static constexpr std::size_t BlockSize = 1 << 20;

        /// Independently allocated storage whose address survives growth of the block list.
        struct Block
        {
            std::unique_ptr<std::byte[]> Data; ///< Allocation backing spans handed to consumers.
            std::size_t Size = 0;              ///< Capacity in bytes including space for padding.
        };

        std::vector<Block> blocks; ///< Owned allocations retained across resets.
        std::size_t block = 0;     ///< Index searched first for the next contiguous copy.
        std::size_t offset = 0;    ///< First unused byte in the current block.
        std::size_t used = 0;      ///< Aligned bytes consumed across all blocks since Reset.
    };
}
