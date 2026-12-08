#include <runner/nv2a/ContentHash.hpp>

#include "nv2a/ContentHashing.hpp"

#include <initializer_list>

namespace runner::nv2a
{
    using hashing::HashFunction;

    std::uint64_t hashing::hashScalar(const std::byte* bytes, std::size_t size) noexcept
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
                lanes[lane] = hashing::mix(lanes[lane], words[lane]);
            }
        }
        return hashing::finish(lanes, bytes, offset, size);
    }

    namespace
    {
        HashFunction functionOf(HashPath path) noexcept
        {
            const HashFunction function = path == HashPath::Scalar ? nullptr : hashing::architectureHash(path);
            return function ? function : hashing::hashScalar;
        }

        HashFunction fastest() noexcept
        {
            for (const HashPath path : { HashPath::AVX512, HashPath::AVX2 })
            {
                if (const HashFunction function = hashing::architectureHash(path))
                {
                    return function;
                }
            }
            return hashing::hashScalar;
        }
    }

    bool hashPathSupported(HashPath path) noexcept
    {
        return path == HashPath::Scalar || hashing::architectureHash(path) != nullptr;
    }

    std::uint64_t hashContents(const std::byte* bytes, std::size_t size) noexcept
    {
        static const HashFunction s_Fastest = fastest();
        return s_Fastest(bytes, size);
    }

    std::uint64_t hashContents(const std::byte* bytes, std::size_t size, HashPath path) noexcept
    {
        return functionOf(path)(bytes, size);
    }
}
