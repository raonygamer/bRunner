#include "support/ByteArena.hpp"

#include <algorithm>
#include <cstring>

namespace blackout::support
{
    std::span<const std::byte> ByteArena::copy(std::span<const std::byte> bytes)
    {
        if (bytes.empty())
        {
            return {};
        }
        const std::size_t size = (bytes.size() + 15) & ~std::size_t{ 15 };
        while (m_Block < m_Blocks.size() && m_Offset + size > m_Blocks[m_Block].Size)
        {
            m_Block++;
            m_Offset = 0;
        }
        if (m_Block == m_Blocks.size())
        {
            const std::size_t blockSize = std::max(size, BlockSize);
            m_Blocks.push_back({ std::make_unique_for_overwrite<std::byte[]>(blockSize), blockSize });
            m_Offset = 0;
        }
        std::byte* destination = m_Blocks[m_Block].Data.get() + m_Offset;
        std::memcpy(destination, bytes.data(), bytes.size());
        m_Offset += size;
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
