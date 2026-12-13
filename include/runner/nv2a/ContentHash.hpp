#pragma once

#include <runner/Export.hpp>

#include <cstddef>
#include <cstdint>

namespace runner::nv2a
{
    /// The ways HashContents runs. All give the same hash.
    enum class HashPath
    {
        Scalar, ///< Portable C++, on every processor.
        AVX2,   ///< 256-bit vectors, on amd64 processors with AVX2.
        AVX512, ///< 512-bit vectors, on amd64 processors with AVX-512F.
    };

    /// Whether this build and processor can run a hash path.
    /// @param path The path to ask about.
    /// @return True if HashContents can run @p path here; Scalar always can.
    RUNNER_API bool HashPathSupported(HashPath path) noexcept;

    /// A fast hash of title data, kilobytes to megabytes of it, to tell whether data that was
    /// written changed.
    ///
    /// Not for hash tables keyed on small values. Runs the fastest path the processor has, chosen
    /// once on the first call.
    /// @param bytes The first byte of the data.
    /// @param size The data's length in bytes; 0 hashes nothing.
    /// @return The hash, the same on every path.
    RUNNER_API std::uint64_t HashContents(const std::byte* bytes, std::size_t size) noexcept;
    /// A fast hash of title data through a chosen path, to test and measure each.
    /// @param bytes The first byte of the data.
    /// @param size The data's length in bytes.
    /// @param path The path to run. It must be supported (see HashPathSupported); an unsupported
    ///             one runs the scalar path instead.
    /// @return The hash, the same as HashContents(bytes, size) gives.
    RUNNER_API std::uint64_t HashContents(const std::byte* bytes, std::size_t size, HashPath path) noexcept;
}
