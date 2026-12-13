#pragma once

#include <runner/nv2a/ContentHash.hpp>

#include <cstddef>
#include <cstdint>
#include <cstring>

/// The content hash's parts shared between ContentHash.cpp and the architectures' own paths, in
/// amd64/ and aarch64/.
///
/// The hash runs 32 lanes, each taking every 32nd word of the data, so that their multiplies
/// overlap rather than wait on one another. A lane steps as FNV-1a over words with a shift to mix
/// the high bits down; the lanes are then folded in order, and the words and bytes past the last
/// whole stripe of 256 bytes follow. Each lane is sensitive to the order of its words, and the
/// lanes to their place.
///
/// The prime is 2^40 + 0x1B3, so the vector paths multiply by it exactly with a shift and two
/// 32-bit multiplies, which AVX2 and AVX-512F have, and all paths agree.
namespace runner::nv2a::hashing
{
    /// FNV-1a's 64-bit offset basis: lane i starts at Basis + i, and the fold at Basis ^ size.
    inline constexpr std::uint64_t Basis = 0xCBF29CE484222325ull;
    /// The multiplier, 2^40 + 0x1B3: FNV-1a's 64-bit prime.
    inline constexpr std::uint64_t Prime = 0x100000001B3ull;
    /// Prime's low 32 bits, which the vector paths multiply by; the 2^40 is a shift.
    inline constexpr std::uint32_t PrimeLow = 0x1B3;
    /// How many lanes the hash runs, each over every LaneCount-th 64-bit word.
    inline constexpr std::size_t LaneCount = 32;
    /// The bytes one step of all lanes takes: one word per lane.
    inline constexpr std::size_t StripeSize = LaneCount * 8;

    /// Steps a lane, or the fold, by one word.
    /// @param hash The lane's hash so far.
    /// @param word The next 64-bit word of data.
    /// @return The new hash: FNV-1a's step over the word, then its high bits shifted down into it.
    inline std::uint64_t Mix(std::uint64_t hash, std::uint64_t word) noexcept
    {
        hash = (hash ^ word) * Prime;
        return hash ^ hash >> 29;
    }

    /// Folds the lanes, then hashes what follows the last whole stripe.
    /// @param lanes The lanes' hashes after every whole stripe.
    /// @param bytes The first byte of the data.
    /// @param offset Where the whole stripes end.
    /// @param size The data's length in bytes.
    /// @return The hash of all @p size bytes.
    inline std::uint64_t Finish(const std::uint64_t (&lanes)[LaneCount], const std::byte* bytes, std::size_t offset, std::size_t size) noexcept
    {
        std::uint64_t hash = Basis ^ size;
        for (const std::uint64_t lane : lanes)
        {
            hash = Mix(hash, lane);
        }
        for (; offset + 8 <= size; offset += 8)
        {
            std::uint64_t word;
            std::memcpy(&word, bytes + offset, 8);
            hash = Mix(hash, word);
        }
        for (; offset < size; offset++)
        {
            hash = (hash ^ static_cast<std::uint64_t>(bytes[offset])) * Prime;
        }
        return hash;
    }

    /// A path's hash function, with HashContents's parameters and result.
    using HashFunction = std::uint64_t (*)(const std::byte* bytes, std::size_t size) noexcept;

    /// The portable path, which every processor runs and the others must agree with.
    /// @param bytes The first byte of the data.
    /// @param size The data's length in bytes.
    /// @return The hash.
    std::uint64_t HashScalar(const std::byte* bytes, std::size_t size) noexcept;

    /// The architecture's own function for a path, defined in amd64/ or aarch64/.
    /// @param path The path wanted.
    /// @return The function, where this architecture has it and the processor runs it; null
    ///         otherwise, and always for HashPath::Scalar.
    HashFunction ArchitectureHash(HashPath path) noexcept;
}
