#pragma once

#include <runner/nv2a/IndexBounds.hpp>

#include <cstddef>
#include <cstdint>

/// @file
/// The index widening's parts shared between IndexBounds.cpp and the architectures' own paths, in
/// amd64/ and aarch64/.
namespace runner::nv2a
{
    /// A path's widening function: widens @p count elements at @p elements on into @p indices,
    /// if supplied, and returns their bounds.
    using WidenFunction = IndexBounds (*)(const std::uint16_t* elements, std::size_t count, std::uint32_t* indices) noexcept;

    /// The portable path, which every processor runs and the others finish their tails with.
    /// @param elements The first 16-bit index.
    /// @param count How many indices to scan.
    /// @param indices Output for @p count 32-bit indices, or null to find bounds alone.
    /// @return The indices' bounds; empty bounds where @p count is 0.
    IndexBounds WidenScalar(const std::uint16_t* elements, std::size_t count, std::uint32_t* indices) noexcept;

    /// The architecture's own function for a path, defined in amd64/ or aarch64/.
    /// @param path The path wanted.
    /// @return The function, where this architecture has it and the processor runs it; null
    ///         otherwise, and always for IndexPath::Scalar.
    WidenFunction ArchitectureWidening(IndexPath path) noexcept;
}
