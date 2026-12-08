#include <runner/nv2a/IndexBounds.hpp>

#include "nv2a/IndexWidening.hpp"

#include <algorithm>
#include <initializer_list>
#include <limits>

namespace runner::nv2a
{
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

    namespace
    {
        WidenFunction functionOf(IndexPath path) noexcept
        {
            const WidenFunction function = path == IndexPath::Scalar ? nullptr : architectureWidening(path);
            return function ? function : widenScalar;
        }

        WidenFunction fastest() noexcept
        {
            for (const IndexPath path : { IndexPath::AVX512, IndexPath::AVX2 })
            {
                if (const WidenFunction function = architectureWidening(path))
                {
                    return function;
                }
            }
            return widenScalar;
        }
    }

    bool indexPathSupported(IndexPath path) noexcept
    {
        return path == IndexPath::Scalar || architectureWidening(path) != nullptr;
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
