#include "nv2a/ContentHash.hpp"

#include "platform/CPUFeatures.hpp"

#include <cstring>
#include <initializer_list>

#if defined(__x86_64__) || defined(_M_X64)
#define BRUNNER_HASH_X86 1
#include <immintrin.h>
#endif

namespace brunner::nv2a
{
    // The hash runs 32 lanes, each taking every 32nd word of the data, so that their
    // multiplies overlap rather than wait on one another. A lane steps as FNV-1a over words
    // with a shift to mix the high bits down; the lanes are then folded in order, and the
    // words and bytes past the last whole stripe of 256 bytes follow. Each lane is sensitive
    // to the order of its words, and the lanes to their place.
    //
    // The prime is 2^40 + 0x1B3, so the vector paths multiply by it exactly with a shift and
    // two 32-bit multiplies, which AVX2 and AVX-512F have, and all paths agree.
    namespace
    {
        constexpr std::uint64_t s_Basis = 0xCBF29CE484222325ull;
        constexpr std::uint64_t s_Prime = 0x100000001B3ull;
        constexpr std::uint32_t s_PrimeLow = 0x1B3;
        constexpr std::size_t s_LaneCount = 32;
        constexpr std::size_t s_StripeSize = s_LaneCount * 8;

        std::uint64_t mix(std::uint64_t hash, std::uint64_t word) noexcept
        {
            hash = (hash ^ word) * s_Prime;
            return hash ^ hash >> 29;
        }

        // Folds the lanes, then hashes what follows offset.
        std::uint64_t finish(const std::uint64_t (&lanes)[s_LaneCount], const std::byte* bytes, std::size_t offset, std::size_t size) noexcept
        {
            std::uint64_t hash = s_Basis ^ size;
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
                hash = (hash ^ static_cast<std::uint64_t>(bytes[offset])) * s_Prime;
            }
            return hash;
        }

        std::uint64_t hashScalar(const std::byte* bytes, std::size_t size) noexcept
        {
            std::uint64_t lanes[s_LaneCount];
            for (std::size_t lane = 0; lane < s_LaneCount; lane++)
            {
                lanes[lane] = s_Basis + lane;
            }
            std::size_t offset = 0;
            for (; offset + s_StripeSize <= size; offset += s_StripeSize)
            {
                std::uint64_t words[s_LaneCount];
                std::memcpy(words, bytes + offset, sizeof(words));
                for (std::size_t lane = 0; lane < s_LaneCount; lane++)
                {
                    lanes[lane] = mix(lanes[lane], words[lane]);
                }
            }
            return finish(lanes, bytes, offset, size);
        }

#ifdef BRUNNER_HASH_X86
        [[gnu::target("avx2")]] __m256i mixAVX2(__m256i hash, __m256i words) noexcept
        {
            const __m256i primeLow = _mm256_set1_epi64x(s_PrimeLow);
            hash = _mm256_xor_si256(hash, words);
            __m256i product = _mm256_add_epi64(_mm256_slli_epi64(hash, 40), _mm256_mul_epu32(hash, primeLow));
            product = _mm256_add_epi64(product, _mm256_slli_epi64(_mm256_mul_epu32(_mm256_srli_epi64(hash, 32), primeLow), 32));
            return _mm256_xor_si256(product, _mm256_srli_epi64(product, 29));
        }

        [[gnu::target("avx2")]] std::uint64_t hashAVX2(const std::byte* bytes, std::size_t size) noexcept
        {
            constexpr std::size_t VectorCount = s_LaneCount / 4;
            __m256i lanes[VectorCount];
            for (std::size_t vector = 0; vector < VectorCount; vector++)
            {
                const auto first = static_cast<long long>(s_Basis + vector * 4);
                lanes[vector] = _mm256_setr_epi64x(first, first + 1, first + 2, first + 3);
            }
            std::size_t offset = 0;
            for (; offset + s_StripeSize <= size; offset += s_StripeSize)
            {
                for (std::size_t vector = 0; vector < VectorCount; vector++)
                {
                    lanes[vector] = mixAVX2(lanes[vector], _mm256_loadu_si256(reinterpret_cast<const __m256i*>(bytes + offset + vector * 32)));
                }
            }
            std::uint64_t folded[s_LaneCount];
            for (std::size_t vector = 0; vector < VectorCount; vector++)
            {
                _mm256_storeu_si256(reinterpret_cast<__m256i*>(folded + vector * 4), lanes[vector]);
            }
            return finish(folded, bytes, offset, size);
        }

        [[gnu::target("avx512f")]] __m512i mixAVX512(__m512i hash, __m512i words) noexcept
        {
            const __m512i primeLow = _mm512_set1_epi64(s_PrimeLow);
            hash = _mm512_xor_si512(hash, words);
            __m512i product = _mm512_add_epi64(_mm512_slli_epi64(hash, 40), _mm512_mul_epu32(hash, primeLow));
            product = _mm512_add_epi64(product, _mm512_slli_epi64(_mm512_mul_epu32(_mm512_srli_epi64(hash, 32), primeLow), 32));
            return _mm512_xor_si512(product, _mm512_srli_epi64(product, 29));
        }

        [[gnu::target("avx512f")]] std::uint64_t hashAVX512(const std::byte* bytes, std::size_t size) noexcept
        {
            constexpr std::size_t VectorCount = s_LaneCount / 8;
            const __m512i steps = _mm512_setr_epi64(0, 1, 2, 3, 4, 5, 6, 7);
            __m512i lanes[VectorCount];
            for (std::size_t vector = 0; vector < VectorCount; vector++)
            {
                lanes[vector] = _mm512_add_epi64(_mm512_set1_epi64(static_cast<long long>(s_Basis + vector * 8)), steps);
            }
            std::size_t offset = 0;
            for (; offset + s_StripeSize <= size; offset += s_StripeSize)
            {
                for (std::size_t vector = 0; vector < VectorCount; vector++)
                {
                    lanes[vector] = mixAVX512(lanes[vector], _mm512_loadu_si512(bytes + offset + vector * 64));
                }
            }
            std::uint64_t folded[s_LaneCount];
            for (std::size_t vector = 0; vector < VectorCount; vector++)
            {
                _mm512_storeu_si512(folded + vector * 8, lanes[vector]);
            }
            return finish(folded, bytes, offset, size);
        }
#endif

        using HashFunction = std::uint64_t (*)(const std::byte*, std::size_t) noexcept;

        HashFunction functionOf(HashPath path) noexcept
        {
            switch (path)
            {
#ifdef BRUNNER_HASH_X86
            case HashPath::AVX2:
                return hashAVX2;
            case HashPath::AVX512:
                return hashAVX512;
#endif
            default:
                return hashScalar;
            }
        }

        HashFunction fastest() noexcept
        {
            for (const HashPath path : { HashPath::AVX512, HashPath::AVX2 })
            {
                if (hashPathSupported(path))
                {
                    return functionOf(path);
                }
            }
            return hashScalar;
        }
    }

    bool hashPathSupported(HashPath path) noexcept
    {
        switch (path)
        {
        case HashPath::Scalar:
            return true;
#ifdef BRUNNER_HASH_X86
        case HashPath::AVX2:
            return platform::cpuFeatures().AVX2;
        case HashPath::AVX512:
            return platform::cpuFeatures().AVX512F;
#endif
        default:
            return false;
        }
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
