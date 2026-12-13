#include "d3d/VertexPacking.hpp"
#include "Check.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

/// Checks inline vertex submission against the shader's input order.
namespace runner::tests
{
    namespace
    {
        /// Exercises reordered attributes and both short and wide runs at unaligned offsets.
        const TestCase VertexPacking("Inline vertices keep their input order, skips and stride", []
        {
            constexpr unsigned Count = 37;
            for (unsigned words = 1; words <= 16; ++words)
            {
                // Read the last attribute before the middle one. Leave a byte between vertices.
                const unsigned width = words * 4;
                const unsigned stride = width + 17;
                const d3d::layout::UPSpan spans[] = {
                    { words, 12 },
                    { 1, -12 },
                    { 2, 5 },
                };
                std::vector<std::byte> input(Count * stride);
                for (std::size_t i = 0; i < input.size(); ++i)
                {
                    input[i] = static_cast<std::byte>(i % 251);
                }
                std::vector<std::byte> expected;
                for (unsigned i = 0; i < Count; ++i)
                {
                    const auto first = input.begin() + i * stride;
                    expected.insert(expected.end(), first, first + width);
                    expected.insert(expected.end(), first + width + 12, first + width + 16);
                    expected.insert(expected.end(), first + width + 4, first + width + 12);
                }
                std::vector<std::byte> packed(expected.size());
                d3d::PackVertices(spans, Count, input.data(), packed.data());
                RUNNER_CHECK(packed == expected);
            }
        });

        /// The final skip can repeat the same source vertex for the entire draw.
        const TestCase RepeatedVertex("Zero stride repeats exactly one input run", []
        {
            constexpr d3d::layout::UPSpan Spans[] = { { 5, -20 } };
            constexpr std::array<std::uint32_t, 5> Vertex = { 1, 2, 3, 4, 5 };
            std::array<std::uint32_t, 15> packed = {};
            d3d::PackVertices(Spans, 3, std::as_bytes(std::span(Vertex)).data(), std::as_writable_bytes(std::span(packed)).data());
            for (unsigned i = 0; i < 3; ++i)
            {
                RUNNER_CHECK(std::equal(Vertex.begin(), Vertex.end(), packed.begin() + i * Vertex.size()));
            }
        });
    }
}
