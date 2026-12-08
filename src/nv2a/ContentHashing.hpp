#pragma once

#include <runner/nv2a/ContentHash.hpp>

#include <cstddef>
#include <cstdint>
#include <cstring>

// Between ContentHash.cpp and the architectures' own paths, in amd64/ and aarch64/.
namespace runner::nv2a::hashing
{
    // The hash runs 32 lanes, each taking every 32nd word of the data, so that their
    // multiplies overlap rather than wait on one another. A lane steps as FNV-1a over words
    // with a shift to mix the high bits down; the lanes are then folded in order, and the
    // words and bytes past the last whole stripe of 256 bytes follow. Each lane is sensitive
    // to the order of its words, and the lanes to their place.
    //
    // The prime is 2^40 + 0x1B3, so the vector paths multiply by it exactly with a shift and
    // two 32-bit multiplies, which AVX2 and AVX-512F have, and all paths agree.
    inline constexpr std::uint64_t Basis = 0xCBF29CE484222325ull;
    inline constexpr std::uint64_t Prime = 0x100000001B3ull;
    inline constexpr std::uint32_t PrimeLow = 0x1B3;
    inline constexpr std::size_t LaneCount = 32;
    inline constexpr std::size_t StripeSize = LaneCount * 8;

    inline std::uint64_t mix(std::uint64_t hash, std::uint64_t word) noexcept
    {
        hash = (hash ^ word) * Prime;
        return hash ^ hash >> 29;
    }

    // Folds the lanes, then hashes what follows offset.
    inline std::uint64_t finish(const std::uint64_t (&lanes)[LaneCount], const std::byte* bytes, std::size_t offset, std::size_t size) noexcept
    {
        std::uint64_t hash = Basis ^ size;
        for (const std::uint64_t lane : lanes)
        {
            hash = mix(hash, lane);
        }
        for (; offset + 8 <= size; offset += 8)
        {
            std::uint64_t word;
            std::memcpy(&word, bytes + offset, 8);
            hash = mix(hash, word);
        }
        for (; offset < size; offset++)
        {
            hash = (hash ^ static_cast<std::uint64_t>(bytes[offset])) * Prime;
        }
        return hash;
    }

    using HashFunction = std::uint64_t (*)(const std::byte* bytes, std::size_t size) noexcept;

    std::uint64_t hashScalar(const std::byte* bytes, std::size_t size) noexcept;

    // The architecture's function for path, where the processor runs it; null elsewhere.
    HashFunction architectureHash(HashPath path) noexcept;
}
