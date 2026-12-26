#pragma once

#include <runner/Export.hpp>

#include <runner/Context.hpp>

#include <bjit/guest/Memory.hpp>

#include <concepts>
#include <filesystem>
#include <optional>

/// Executable image types supplied by bJIT.
namespace bjit::xbe
{
    class File;
}

/// Maps symbols named by their USA addresses to the running release through ReleaseAddress.
namespace runner::game
{
    /// @param path User-selected disc image.
    /// @return Whether default.xbe belongs to a known BLACK revision.
    RUNNER_API bool IsSupportedImage(const std::filesystem::path& path);

    /// Identifies the title by its executable header timestamp.
    ///
    /// @param image Parsed title executable.
    /// @return The matching release, or no value for an unknown timestamp or short header.
    RUNNER_API std::optional<Revision> Identify(const bjit::xbe::File& image);

    /// What the USA release has at Value, in the release being run.
    struct RUNNER_API Address
    {
        bjit::guest::Address Value; ///< Guest address before applying release-specific relocation.

        /// Maps the USA address to the running release.
        ///
        /// @note Use only after the runner has identified the executable.
        /// @return The corresponding guest address.
        operator bjit::guest::Address() const noexcept;

        /// Applies a byte offset in the USA address space before relocation.
        ///
        /// @tparam T Integral type of the displacement.
        /// @param offset Byte displacement from this symbol.
        /// @return A new address resolved when converted to a guest address.
        template <std::integral T>
        constexpr Address operator+(T offset) const noexcept
        {
            return { static_cast<bjit::guest::Address>(Value + offset) };
        }
    };
}
