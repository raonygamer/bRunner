#pragma once

#include <brunner/Export.hpp>

#include <cstddef>
#include <cstdint>

namespace brunner::nv2a
{
    // The ways hashContents runs. All give the same hash.
    enum class HashPath
    {
        Scalar,
        AVX2,
        AVX512,
    };

    // Whether this build and processor can run path.
    BRUNNER_API bool hashPathSupported(HashPath path) noexcept;

    // A fast hash of title data, kilobytes to megabytes of it, to tell whether data that
    // was written changed. Not for hash tables keyed on small values. Runs the fastest path
    // the processor has, chosen once.
    BRUNNER_API std::uint64_t hashContents(const std::byte* bytes, std::size_t size) noexcept;
    // The same through path, which must be supported.
    BRUNNER_API std::uint64_t hashContents(const std::byte* bytes, std::size_t size, HashPath path) noexcept;
}
