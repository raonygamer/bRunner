#include <runner/nv2a/IndexBounds.hpp>

#include "nv2a/IndexWidening.hpp"

#include <algorithm>
#include <initializer_list>
#include <limits>

namespace runner::nv2a
{
    IndexBounds WidenScalar(const std::uint16_t* elements, std::size_t count, std::uint32_t* indices) noexcept
    {
        std::uint16_t lowest = std::numeric_limits<std::uint16_t>::max();
        std::uint16_t highest = 0;
        for (std::size_t i = 0; i < count; i++)
        {
            const std::uint16_t element = elements[i];
            if (indices)
            {
                indices[i] = element;
            }
            lowest = std::min(lowest, element);
            highest = std::max(highest, element);
        }
        return count != 0 ? IndexBounds{ lowest, highest } : IndexBounds{};
    }

    namespace
    {
        /// The function that runs a path.
        /// @param path The path wanted.
        /// @return The architecture's function for @p path, or WidenScalar where it has none.
        WidenFunction FunctionOf(IndexPath path) noexcept
        {
            const WidenFunction function = path == IndexPath::Scalar ? nullptr : ArchitectureWidening(path);
            return function ? function : WidenScalar;
        }

        /// The fastest path this processor runs, trying AVX-512 then AVX2.
        /// @return The fastest path's function, WidenScalar where no other runs.
        WidenFunction GetFastest() noexcept
        {
            for (const IndexPath path : { IndexPath::AVX512, IndexPath::AVX2 })
            {
                if (const WidenFunction function = ArchitectureWidening(path))
                {
                    return function;
                }
            }
            return WidenScalar;
        }
    }

    bool IsIndexPathSupported(IndexPath path) noexcept
    {
        return path == IndexPath::Scalar || ArchitectureWidening(path) != nullptr;
    }

    IndexBounds GetIndexBounds(std::span<const std::uint16_t> elements) noexcept
    {
        static const WidenFunction Fastest = GetFastest();
        return Fastest(elements.data(), elements.size(), nullptr);
    }

    IndexBounds GetIndexBounds(std::span<const std::uint16_t> elements, IndexPath path) noexcept
    {
        return FunctionOf(path)(elements.data(), elements.size(), nullptr);
    }

    IndexBounds WidenIndices(std::span<const std::uint16_t> elements, std::vector<std::uint32_t>& indices)
    {
        static const WidenFunction Fastest = GetFastest();
        indices.resize(elements.size());
        return Fastest(elements.data(), elements.size(), indices.data());
    }

    IndexBounds WidenIndices(std::span<const std::uint16_t> elements, std::vector<std::uint32_t>& indices, IndexPath path)
    {
        indices.resize(elements.size());
        return FunctionOf(path)(elements.data(), elements.size(), indices.data());
    }
}
