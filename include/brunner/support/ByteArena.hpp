#pragma once

#include <brunner/Export.hpp>

#include <cstddef>
#include <memory>
#include <span>
#include <vector>

namespace brunner::support
{
    // Copies of bytes that work recorded on one thread reads on another. Copies stay where
    // they are until reset, which keeps the blocks for the copies after it.
    class BRUNNER_API ByteArena
    {
    public:
        ByteArena() = default;
        ByteArena(ByteArena&&) noexcept = default;
        ByteArena& operator=(ByteArena&&) noexcept = default;
        ByteArena(const ByteArena&) = delete;
        ByteArena& operator=(const ByteArena&) = delete;

        // Sixteen-byte aligned, as vertex and uniform data may be read in vectors.
        std::span<const std::byte> copy(std::span<const std::byte> bytes);
        void reset() noexcept;

        // Bytes copied since the last reset.
        std::size_t used() const noexcept
        {
            return m_Used;
        }

    private:
        static constexpr std::size_t BlockSize = 1 << 20;

        struct Block
        {
            std::unique_ptr<std::byte[]> Data;
            std::size_t Size = 0;
        };

        std::vector<Block> m_Blocks;
        std::size_t m_Block = 0;
        std::size_t m_Offset = 0;
        std::size_t m_Used = 0;
    };
}
