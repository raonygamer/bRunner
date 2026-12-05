#include <brunner/nv2a/IndexBounds.hpp>

#include <brunner/platform/CPUFeatures.hpp>

#include <initializer_list>

#if defined(__x86_64__) || defined(_M_X64)
#define BRUNNER_INDEX_X86 1
#include <immintrin.h>
#endif

namespace brunner::nv2a
{
    namespace
    {
        // From count elements at elements on, into indices.
        IndexBounds widenScalar(const std::uint16_t* elements, std::size_t count, std::uint32_t* indices) noexcept
        {
            std::uint16_t lowest = std::numeric_limits<std::uint16_t>::max();
            std::uint16_t highest = 0;
            for (std::size_t i = 0; i < count; i++)
            {
                const std::uint16_t element = elements[i];
                indices[i] = element;
                lowest = std::min(lowest, element);
                highest = std::max(highest, element);
            }
            return count != 0 ? IndexBounds{ lowest, highest } : IndexBounds{};
        }

#ifdef BRUNNER_INDEX_X86
        // The bounds of eight words each of lowest and highest: PHMINPOSUW finds the least
        // word, and the greatest as the least of their complements.
        [[gnu::target("avx2")]] IndexBounds foldBounds(__m128i lowest, __m128i highest) noexcept
        {
            return {
                static_cast<std::uint32_t>(_mm_cvtsi128_si32(_mm_minpos_epu16(lowest)) & 0xFFFF),
                static_cast<std::uint32_t>(~_mm_cvtsi128_si32(_mm_minpos_epu16(_mm_xor_si128(highest, _mm_set1_epi16(-1)))) & 0xFFFF),
            };
        }

        [[gnu::target("avx2")]] IndexBounds widenAVX2(const std::uint16_t* elements, std::size_t count, std::uint32_t* indices) noexcept
        {
            constexpr std::size_t Lanes = 16;
            if (count < Lanes)
            {
                return widenScalar(elements, count, indices);
            }
            __m256i lowest = _mm256_set1_epi16(-1);
            __m256i highest = _mm256_setzero_si256();
            std::size_t i = 0;
            for (; i + Lanes <= count; i += Lanes)
            {
                const __m256i words = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(elements + i));
                lowest = _mm256_min_epu16(lowest, words);
                highest = _mm256_max_epu16(highest, words);
                _mm256_storeu_si256(reinterpret_cast<__m256i*>(indices + i), _mm256_cvtepu16_epi32(_mm256_castsi256_si128(words)));
                _mm256_storeu_si256(reinterpret_cast<__m256i*>(indices + i + 8), _mm256_cvtepu16_epi32(_mm256_extracti128_si256(words, 1)));
            }
            IndexBounds bounds = foldBounds(_mm_min_epu16(_mm256_castsi256_si128(lowest), _mm256_extracti128_si256(lowest, 1)), _mm_max_epu16(_mm256_castsi256_si128(highest), _mm256_extracti128_si256(highest, 1)));
            bounds.add(widenScalar(elements + i, count - i, indices + i));
            return bounds;
        }

        [[gnu::target("avx512f,avx512bw")]] IndexBounds widenAVX512(const std::uint16_t* elements, std::size_t count, std::uint32_t* indices) noexcept
        {
            constexpr std::size_t Lanes = 32;
            if (count < Lanes)
            {
                return widenAVX2(elements, count, indices);
            }
            __m512i lowest = _mm512_set1_epi16(-1);
            __m512i highest = _mm512_setzero_si512();
            std::size_t i = 0;
            for (; i + Lanes <= count; i += Lanes)
            {
                const __m512i words = _mm512_loadu_si512(elements + i);
                lowest = _mm512_min_epu16(lowest, words);
                highest = _mm512_max_epu16(highest, words);
                _mm512_storeu_si512(indices + i, _mm512_cvtepu16_epi32(_mm512_castsi512_si256(words)));
                _mm512_storeu_si512(indices + i + 16, _mm512_cvtepu16_epi32(_mm512_extracti64x4_epi64(words, 1)));
            }
            const __m256i lowest256 = _mm256_min_epu16(_mm512_castsi512_si256(lowest), _mm512_extracti64x4_epi64(lowest, 1));
            const __m256i highest256 = _mm256_max_epu16(_mm512_castsi512_si256(highest), _mm512_extracti64x4_epi64(highest, 1));
            IndexBounds bounds = foldBounds(_mm_min_epu16(_mm256_castsi256_si128(lowest256), _mm256_extracti128_si256(lowest256, 1)), _mm_max_epu16(_mm256_castsi256_si128(highest256), _mm256_extracti128_si256(highest256, 1)));
            // The rest, fewer than 32, half a vector at a time where they fill one.
            bounds.add(widenAVX2(elements + i, count - i, indices + i));
            return bounds;
        }
#endif

        using WidenFunction = IndexBounds (*)(const std::uint16_t*, std::size_t, std::uint32_t*) noexcept;

        WidenFunction functionOf(IndexPath path) noexcept
        {
            switch (path)
            {
#ifdef BRUNNER_INDEX_X86
            case IndexPath::AVX2:
                return widenAVX2;
            case IndexPath::AVX512:
                return widenAVX512;
#endif
            default:
                return widenScalar;
            }
        }

        WidenFunction fastest() noexcept
        {
            for (const IndexPath path : { IndexPath::AVX512, IndexPath::AVX2 })
            {
                if (indexPathSupported(path))
                {
                    return functionOf(path);
                }
            }
            return widenScalar;
        }
    }

    bool indexPathSupported(IndexPath path) noexcept
    {
        switch (path)
        {
        case IndexPath::Scalar:
            return true;
#ifdef BRUNNER_INDEX_X86
        case IndexPath::AVX2:
            return platform::cpuFeatures().AVX2;
        case IndexPath::AVX512:
            // Its tails go to the AVX2 path.
            return platform::cpuFeatures().AVX512BW && platform::cpuFeatures().AVX2;
#endif
        default:
            return false;
        }
    }

    IndexBounds widenIndices(std::span<const std::uint16_t> elements, std::vector<std::uint32_t>& indices)
    {
        static const WidenFunction s_Fastest = fastest();
        indices.resize(elements.size());
        return s_Fastest(elements.data(), elements.size(), indices.data());
    }

    IndexBounds widenIndices(std::span<const std::uint16_t> elements, std::vector<std::uint32_t>& indices, IndexPath path)
    {
        indices.resize(elements.size());
        return functionOf(path)(elements.data(), elements.size(), indices.data());
    }
}
