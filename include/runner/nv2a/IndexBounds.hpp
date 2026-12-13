#pragma once

#include <runner/Export.hpp>

#include <algorithm>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace runner::nv2a
{
    /// The lowest and highest of a primitive's vertex indices, gathered as the indices are, so
    /// that a draw does not read them all again to find the vertices it spans.
    struct RUNNER_API IndexBounds
    {
        std::uint32_t Lowest = std::numeric_limits<std::uint32_t>::max(); ///< The lowest index; the greatest value while empty.
        std::uint32_t Highest = 0;                                        ///< The highest index.

        /// Whether no index has been added.
        /// @return True while Lowest is above Highest, as the bounds start.
        bool IsEmpty() const noexcept
        {
            return Lowest > Highest;
        }

        /// Widens the bounds to take in an index.
        /// @param index The index.
        void Add(std::uint32_t index) noexcept
        {
            Lowest = std::min(Lowest, index);
            Highest = std::max(Highest, index);
        }

        /// Widens the bounds to take in other bounds.
        /// @param other The bounds to take in; empty ones change nothing.
        void Add(const IndexBounds& other) noexcept
        {
            Lowest = std::min(Lowest, other.Lowest);
            Highest = std::max(Highest, other.Highest);
        }
    };

    /// The ways indices are scanned; all give the same results.
    enum class IndexPath
    {
        Scalar, ///< Portable C++, on every processor.
        AVX2,   ///< 256-bit vectors, on amd64 processors with AVX2.
        AVX512  ///< 512-bit vectors, on amd64 processors with AVX-512BW and AVX2.
    };

    /// Whether this build and processor can run an index path.
    /// @param path The path to ask about.
    /// @return True if WidenIndices can run @p path here; Scalar always can.
    RUNNER_API bool IsIndexPathSupported(IndexPath path) noexcept;

    /// Finds the vertex range of an index buffer in its original width.
    /// @param elements The indices to scan.
    /// @return The inclusive range, empty for an empty buffer.
    RUNNER_API IndexBounds GetIndexBounds(std::span<const std::uint16_t> elements) noexcept;

    /// Finds the vertex range using a particular scan.
    /// @param elements The indices to scan.
    /// @param path The requested path, falling back to scalar if unsupported.
    /// @return The inclusive range, empty for an empty buffer.
    RUNNER_API IndexBounds GetIndexBounds(std::span<const std::uint16_t> elements, IndexPath path) noexcept;

    /// Replaces indices with elements, widened, and returns their bounds, in one pass, on the
    /// fastest path the processor has (chosen once on the first call).
    /// @param elements The 16-bit indices, as the title gave them.
    /// @param indices Resized to the elements' count and filled with them as 32-bit indices.
    /// @return The elements' bounds; empty bounds where there are no elements.
    RUNNER_API IndexBounds WidenIndices(std::span<const std::uint16_t> elements, std::vector<std::uint32_t>& indices);
    /// Replaces indices with elements, widened, and returns their bounds, on a chosen path: for
    /// tests.
    /// @param elements The 16-bit indices, as the title gave them.
    /// @param indices Resized to the elements' count and filled with them as 32-bit indices.
    /// @param path The path to run. It must be supported (see IsIndexPathSupported); an
    ///             unsupported one runs the scalar path instead.
    /// @return The elements' bounds; empty bounds where there are no elements.
    RUNNER_API IndexBounds WidenIndices(std::span<const std::uint16_t> elements, std::vector<std::uint32_t>& indices, IndexPath path);
}
