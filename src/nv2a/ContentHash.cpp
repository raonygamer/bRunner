#include <runner/nv2a/ContentHash.hpp>

#include "nv2a/ContentHashing.hpp"

#include <initializer_list>

namespace runner::nv2a
{
    using hashing::HashFunction;

    std::uint64_t hashing::HashScalar(const std::byte* bytes, std::size_t size) noexcept
    {
        std::uint64_t lanes[hashing::LaneCount];
        for (std::size_t lane = 0; lane < hashing::LaneCount; lane++)
        {
            lanes[lane] = hashing::Basis + lane;
        }
        std::size_t offset = 0;
        for (; offset + hashing::StripeSize <= size; offset += hashing::StripeSize)
        {
            std::uint64_t words[hashing::LaneCount];
            std::memcpy(words, bytes + offset, sizeof(words));
            for (std::size_t lane = 0; lane < hashing::LaneCount; lane++)
            {
                lanes[lane] = hashing::Mix(lanes[lane], words[lane]);
            }
        }
        return hashing::Finish(lanes, bytes, offset, size);
    }

    namespace
    {
        /// The function that runs a path.
        /// @param path The path wanted.
        /// @return The architecture's function for @p path, or HashScalar where it has none.
        HashFunction FunctionOf(HashPath path) noexcept
        {
            const HashFunction function = path == HashPath::Scalar ? nullptr : hashing::ArchitectureHash(path);
            return function ? function : hashing::HashScalar;
        }

        /// The fastest path this processor runs, trying AVX-512 then AVX2.
        /// @return The fastest path's function, HashScalar where no other runs.
        HashFunction GetFastest() noexcept
        {
            for (const HashPath path : { HashPath::AVX512, HashPath::AVX2 })
            {
                if (const HashFunction function = hashing::ArchitectureHash(path))
                {
                    return function;
                }
            }
            return hashing::HashScalar;
        }
    }

    bool HashPathSupported(HashPath path) noexcept
    {
        return path == HashPath::Scalar || hashing::ArchitectureHash(path) != nullptr;
    }

    std::uint64_t HashContents(const std::byte* bytes, std::size_t size) noexcept
    {
        static const HashFunction Fastest = GetFastest();
        return Fastest(bytes, size);
    }

    std::uint64_t HashContents(const std::byte* bytes, std::size_t size, HashPath path) noexcept
    {
        return FunctionOf(path)(bytes, size);
    }
}
