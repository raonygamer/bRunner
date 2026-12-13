#include "nv2a/ContentHashing.hpp"

#include <runner/platform/CPUFeatures.hpp>

#include <immintrin.h>

namespace runner::nv2a::hashing
{
    namespace
    {
        /// Steps four lanes by one word each, as Mix does.
        /// @param hash The four lanes' hashes.
        /// @param words The next word of each lane.
        /// @return The four new hashes.
        [[gnu::target("avx2")]] __m256i MixAVX2(__m256i hash, __m256i words) noexcept
        {
            const __m256i primeLow = _mm256_set1_epi64x(PrimeLow);
            hash = _mm256_xor_si256(hash, words);
            __m256i product = _mm256_add_epi64(_mm256_slli_epi64(hash, 40), _mm256_mul_epu32(hash, primeLow));
            product = _mm256_add_epi64(product, _mm256_slli_epi64(_mm256_mul_epu32(_mm256_srli_epi64(hash, 32), primeLow), 32));
            return _mm256_xor_si256(product, _mm256_srli_epi64(product, 29));
        }

        /// The AVX2 path: the lanes in eight 256-bit vectors.
        /// @param bytes The first byte of the data.
        /// @param size The data's length in bytes.
        /// @return The hash, the same as HashScalar's.
        [[gnu::target("avx2")]] std::uint64_t HashAVX2(const std::byte* bytes, std::size_t size) noexcept
        {
            constexpr std::size_t VectorCount = LaneCount / 4;
            __m256i lanes[VectorCount];
            for (std::size_t vector = 0; vector < VectorCount; vector++)
            {
                const auto first = static_cast<long long>(Basis + vector * 4);
                lanes[vector] = _mm256_setr_epi64x(first, first + 1, first + 2, first + 3);
            }
            std::size_t offset = 0;
            for (; offset + StripeSize <= size; offset += StripeSize)
            {
                for (std::size_t vector = 0; vector < VectorCount; vector++)
                {
                    lanes[vector] = MixAVX2(lanes[vector], _mm256_loadu_si256(reinterpret_cast<const __m256i*>(bytes + offset + vector * 32)));
                }
            }
            std::uint64_t folded[LaneCount];
            for (std::size_t vector = 0; vector < VectorCount; vector++)
            {
                _mm256_storeu_si256(reinterpret_cast<__m256i*>(folded + vector * 4), lanes[vector]);
            }
            return Finish(folded, bytes, offset, size);
        }

        /// Steps eight lanes by one word each, as Mix does.
        /// @param hash The eight lanes' hashes.
        /// @param words The next word of each lane.
        /// @return The eight new hashes.
        [[gnu::target("avx512f")]] __m512i MixAVX512(__m512i hash, __m512i words) noexcept
        {
            const __m512i primeLow = _mm512_set1_epi64(PrimeLow);
            hash = _mm512_xor_si512(hash, words);
            __m512i product = _mm512_add_epi64(_mm512_slli_epi64(hash, 40), _mm512_mul_epu32(hash, primeLow));
            product = _mm512_add_epi64(product, _mm512_slli_epi64(_mm512_mul_epu32(_mm512_srli_epi64(hash, 32), primeLow), 32));
            return _mm512_xor_si512(product, _mm512_srli_epi64(product, 29));
        }

        /// The AVX-512F path: the lanes in four 512-bit vectors.
        /// @param bytes The first byte of the data.
        /// @param size The data's length in bytes.
        /// @return The hash, the same as HashScalar's.
        [[gnu::target("avx512f")]] std::uint64_t HashAVX512(const std::byte* bytes, std::size_t size) noexcept
        {
            constexpr std::size_t VectorCount = LaneCount / 8;
            const __m512i steps = _mm512_setr_epi64(0, 1, 2, 3, 4, 5, 6, 7);
            __m512i lanes[VectorCount];
            for (std::size_t vector = 0; vector < VectorCount; vector++)
            {
                lanes[vector] = _mm512_add_epi64(_mm512_set1_epi64(static_cast<long long>(Basis + vector * 8)), steps);
            }
            std::size_t offset = 0;
            for (; offset + StripeSize <= size; offset += StripeSize)
            {
                for (std::size_t vector = 0; vector < VectorCount; vector++)
                {
                    lanes[vector] = MixAVX512(lanes[vector], _mm512_loadu_si512(bytes + offset + vector * 64));
                }
            }
            std::uint64_t folded[LaneCount];
            for (std::size_t vector = 0; vector < VectorCount; vector++)
            {
                _mm512_storeu_si512(folded + vector * 8, lanes[vector]);
            }
            return Finish(folded, bytes, offset, size);
        }
    }

    HashFunction ArchitectureHash(HashPath path) noexcept
    {
        const platform::CPUFeatures& features = platform::GetCPUFeatures();
        switch (path)
        {
        case HashPath::AVX2:
            return features.AVX2 ? HashAVX2 : nullptr;
        case HashPath::AVX512:
            return features.AVX512F ? HashAVX512 : nullptr;
        default:
            return nullptr;
        }
    }
}
