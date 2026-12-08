#pragma once

#include <runner/nv2a/IndexBounds.hpp>

#include <cstddef>
#include <cstdint>

// Between IndexBounds.cpp and the architectures' own paths, in amd64/ and aarch64/.
namespace runner::nv2a
{
    // Widens count elements at elements on into indices, with their bounds.
    using WidenFunction = IndexBounds (*)(const std::uint16_t* elements, std::size_t count, std::uint32_t* indices) noexcept;

    IndexBounds widenScalar(const std::uint16_t* elements, std::size_t count, std::uint32_t* indices) noexcept;

    // The architecture's function for path, where the processor runs it; null elsewhere.
    WidenFunction architectureWidening(IndexPath path) noexcept;
}
