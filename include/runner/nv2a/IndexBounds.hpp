#pragma once

#include <runner/Export.hpp>

#include <algorithm>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace runner::nv2a
{
    // The lowest and highest of a primitive's vertex indices, gathered as the indices are,
    // so that a draw does not read them all again to find the vertices it spans.
    struct RUNNER_API IndexBounds
    {
        std::uint32_t Lowest = std::numeric_limits<std::uint32_t>::max();
        std::uint32_t Highest = 0;

        bool empty() const noexcept
        {
            return Lowest > Highest;
        }

        void add(std::uint32_t index) noexcept
        {
            Lowest = std::min(Lowest, index);
            Highest = std::max(Highest, index);
        }

        void add(const IndexBounds& other) noexcept
        {
            Lowest = std::min(Lowest, other.Lowest);
            Highest = std::max(Highest, other.Highest);
        }
    };

    // The ways indices are widened; all give the same results.
    enum class IndexPath
    {
        Scalar,
        AVX2,
        AVX512
    };

    RUNNER_API bool indexPathSupported(IndexPath path) noexcept;

    // Replaces indices with elements, widened, and returns their bounds, in one pass: on
    // the fastest path the processor has.
    RUNNER_API IndexBounds widenIndices(std::span<const std::uint16_t> elements, std::vector<std::uint32_t>& indices);
    // On path, which must be supported: for tests.
    RUNNER_API IndexBounds widenIndices(std::span<const std::uint16_t> elements, std::vector<std::uint32_t>& indices, IndexPath path);
}
