#include <runner/support/ByteArena.hpp>

#include <algorithm>
#include <cstring>

namespace runner::support
{
    std::span<const std::byte> ByteArena::Copy(std::span<const std::byte> bytes)
    {
        if (bytes.empty())
        {
            return {};
        }
        const std::size_t size = (bytes.size() + 15) & ~std::size_t{ 15 };
        // In locals, each member stored once: the members are next to each other, and the
        // compiler reads them back together, wider than they were written, which the
        // processor cannot forward from the stores.
        std::size_t blockIndex = block;
        std::size_t blockOffset = offset;
        while (blockIndex < blocks.size() && blockOffset + size > blocks[blockIndex].Size)
        {
            blockIndex++;
            blockOffset = 0;
        }
        if (blockIndex == blocks.size())
        {
            const std::size_t blockSize = std::max(size, BlockSize);
            blocks.push_back({ std::make_unique_for_overwrite<std::byte[]>(blockSize), blockSize });
            blockOffset = 0;
        }
        std::byte* destination = blocks[blockIndex].Data.get() + blockOffset;
        std::memcpy(destination, bytes.data(), bytes.size());
        block = blockIndex;
        offset = blockOffset + size;
        used += size;
        return { destination, bytes.size() };
    }

    void ByteArena::Reset() noexcept
    {
        block = 0;
        offset = 0;
        used = 0;
    }
}
