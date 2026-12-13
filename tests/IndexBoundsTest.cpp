#include "Check.hpp"

#include <runner/nv2a/IndexBounds.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <span>
#include <vector>

namespace runner::tests
{
    namespace
    {
        const TestCase IndexBounds("Widened indices keep their values, and their bounds are the least and greatest", []
        {
            std::vector<std::uint16_t> elements(1000);
            for (std::size_t i = 0; i < elements.size(); i++)
            {
                elements[i] = static_cast<std::uint16_t>(30000 + (i * 7919) % 20011);
            }
            elements[517] = 0xFFFF;
            elements[3] = 5;
            std::vector<std::uint32_t> indices;
            for (const nv2a::IndexPath path : { nv2a::IndexPath::Scalar, nv2a::IndexPath::AVX2, nv2a::IndexPath::AVX512 })
            {
                if (!nv2a::IsIndexPathSupported(path))
                {
                    continue;
                }
                // Every count around the vector widths, then longer ones, from an odd offset.
                for (std::size_t count = 0; count < elements.size() - 1; count += count < 100 ? 1 : 37)
                {
                    const std::span<const std::uint16_t> span(elements.data() + 1, count);
                    const nv2a::IndexBounds bounds = nv2a::WidenIndices(span, indices, path);
                    const auto direct = nv2a::GetIndexBounds(span, path);
                    const auto fastest = nv2a::GetIndexBounds(span);
                    RUNNER_CHECK(direct.Lowest == bounds.Lowest && direct.Highest == bounds.Highest);
                    RUNNER_CHECK(fastest.Lowest == bounds.Lowest && fastest.Highest == bounds.Highest);
                    RUNNER_CHECK(indices.size() == count);
                    RUNNER_CHECK(std::ranges::equal(indices, span));
                    if (count == 0)
                    {
                        RUNNER_CHECK(bounds.IsEmpty());
                        continue;
                    }
                    const auto [lowest, highest] = std::ranges::minmax(span);
                    RUNNER_CHECK(bounds.Lowest == lowest);
                    RUNNER_CHECK(bounds.Highest == highest);
                }
            }
        });
    }
}
