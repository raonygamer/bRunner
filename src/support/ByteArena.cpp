#include <brunner/support/ByteArena.hpp>

#include <algorithm>
#include <cstring>

namespace brunner::support
{
    std::span<const std::byte> ByteArena::copy(std::span<const std::byte> bytes)
    {
        if (bytes.empty())
        {
            return {};
        }
        const std::size_t size = (bytes.size() + 15) & ~std::size_t{ 15 };
        // In locals, each member stored once: the members are next to each other, and the
        // compiler reads them back together, wider than they were written, which the
        // processor cannot forward from the stores.
        std::size_t block = m_Block;
        std::size_t offset = m_Offset;
        while (block < m_Blocks.size() && offset + size > m_Blocks[block].Size)
        {
            block++;
            offset = 0;
        }
        if (block == m_Blocks.size())
        {
            const std::size_t blockSize = std::max(size, BlockSize);
            m_Blocks.push_back({ std::make_unique_for_overwrite<std::byte[]>(blockSize), blockSize });
            offset = 0;
        }
        std::byte* destination = m_Blocks[block].Data.get() + offset;
        std::memcpy(destination, bytes.data(), bytes.size());
        m_Block = block;
        m_Offset = offset + size;
        m_Used += size;
        return { destination, bytes.size() };
    }

    void ByteArena::reset() noexcept
    {
        m_Block = 0;
        m_Offset = 0;
        m_Used = 0;
    }
}
