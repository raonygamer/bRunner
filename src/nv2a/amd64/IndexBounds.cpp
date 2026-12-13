#include "nv2a/IndexWidening.hpp"

#include <runner/platform/CPUFeatures.hpp>

#include <immintrin.h>

namespace runner::nv2a
{
    namespace
    {
        /// The bounds of eight words each of lowest and highest: PHMINPOSUW finds the least word,
        /// and the greatest as the least of their complements.
        /// @param lowest Eight running minimums.
        /// @param highest Eight running maximums.
        /// @return The least of @p lowest and the greatest of @p highest.
        [[gnu::target("avx2")]] IndexBounds FoldBounds(__m128i lowest, __m128i highest) noexcept
        {
            return {
                static_cast<std::uint32_t>(_mm_cvtsi128_si32(_mm_minpos_epu16(lowest)) & 0xFFFF),
                static_cast<std::uint32_t>(~_mm_cvtsi128_si32(_mm_minpos_epu16(_mm_xor_si128(highest, _mm_set1_epi16(-1)))) & 0xFFFF),
            };
        }

        /// The AVX2 path: 16 indices a step, the tail of fewer on WidenScalar.
        /// @param elements The first 16-bit index.
        /// @param count How many indices to scan.
        /// @param indices Output for @p count 32-bit indices, or null to find bounds alone.
        /// @return The indices' bounds; empty bounds where @p count is 0.
        [[gnu::target("avx2")]] IndexBounds WidenAVX2(const std::uint16_t* elements, std::size_t count, std::uint32_t* indices) noexcept
        {
            constexpr std::size_t Lanes = 16;
            if (count < Lanes)
            {
                return WidenScalar(elements, count, indices);
            }
            __m256i lowest = _mm256_set1_epi16(-1);
            __m256i highest = _mm256_setzero_si256();
            std::size_t i = 0;
            for (; i + Lanes <= count; i += Lanes)
            {
                const __m256i words = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(elements + i));
                lowest = _mm256_min_epu16(lowest, words);
                highest = _mm256_max_epu16(highest, words);
                if (indices)
                {
                    _mm256_storeu_si256(reinterpret_cast<__m256i*>(indices + i), _mm256_cvtepu16_epi32(_mm256_castsi256_si128(words)));
                    _mm256_storeu_si256(reinterpret_cast<__m256i*>(indices + i + 8), _mm256_cvtepu16_epi32(_mm256_extracti128_si256(words, 1)));
                }
            }
            IndexBounds bounds = FoldBounds(_mm_min_epu16(_mm256_castsi256_si128(lowest), _mm256_extracti128_si256(lowest, 1)), _mm_max_epu16(_mm256_castsi256_si128(highest), _mm256_extracti128_si256(highest, 1)));
            bounds.Add(WidenScalar(elements + i, count - i, indices ? indices + i : nullptr));
            return bounds;
        }

        /// The AVX-512BW path: 32 indices a step, the tail of fewer on WidenAVX2.
        /// @param elements The first 16-bit index.
        /// @param count How many indices to scan.
        /// @param indices Output for @p count 32-bit indices, or null to find bounds alone.
        /// @return The indices' bounds; empty bounds where @p count is 0.
        /// @note Needs AVX2 as well, for the tail.
        [[gnu::target("avx512f,avx512bw")]] IndexBounds WidenAVX512(const std::uint16_t* elements, std::size_t count, std::uint32_t* indices) noexcept
        {
            constexpr std::size_t Lanes = 32;
            if (count < Lanes)
            {
                return WidenAVX2(elements, count, indices);
            }
            __m512i lowest = _mm512_set1_epi16(-1);
            __m512i highest = _mm512_setzero_si512();
            std::size_t i = 0;
            for (; i + Lanes <= count; i += Lanes)
            {
                const __m512i words = _mm512_loadu_si512(elements + i);
                lowest = _mm512_min_epu16(lowest, words);
                highest = _mm512_max_epu16(highest, words);
                if (indices)
                {
                    _mm512_storeu_si512(indices + i, _mm512_cvtepu16_epi32(_mm512_castsi512_si256(words)));
                    _mm512_storeu_si512(indices + i + 16, _mm512_cvtepu16_epi32(_mm512_extracti64x4_epi64(words, 1)));
                }
            }
            const __m256i lowest256 = _mm256_min_epu16(_mm512_castsi512_si256(lowest), _mm512_extracti64x4_epi64(lowest, 1));
            const __m256i highest256 = _mm256_max_epu16(_mm512_castsi512_si256(highest), _mm512_extracti64x4_epi64(highest, 1));
            IndexBounds bounds = FoldBounds(_mm_min_epu16(_mm256_castsi256_si128(lowest256), _mm256_extracti128_si256(lowest256, 1)), _mm_max_epu16(_mm256_castsi256_si128(highest256), _mm256_extracti128_si256(highest256, 1)));
            // The rest, fewer than 32, half a vector at a time where they fill one.
            bounds.Add(WidenAVX2(elements + i, count - i, indices ? indices + i : nullptr));
            return bounds;
        }
    }

    WidenFunction ArchitectureWidening(IndexPath path) noexcept
    {
        const platform::CPUFeatures& features = platform::GetCPUFeatures();
        switch (path)
        {
        case IndexPath::AVX2:
            return features.AVX2 ? WidenAVX2 : nullptr;
        case IndexPath::AVX512:
            // Its tails go to the AVX2 path.
            return features.AVX512BW && features.AVX2 ? WidenAVX512 : nullptr;
        default:
            return nullptr;
        }
    }
}
