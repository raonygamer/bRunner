#pragma once

#include <runner/Export.hpp>

#include <compare>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace runner::runtime
{
    /// A mod's version, as its manifest gives it: major.minor.patch, with a pre-release after a hyphen, which
    /// comes before the release, and build metadata after a plus, which does not count. Pre-releases compare as
    /// text.
    struct RUNNER_API ModVersion
    {
        std::uint32_t Major = 0; ///< First numeric component compared for precedence.
        std::uint32_t Minor = 0; ///< Second component, compared within a major release.
        std::uint32_t Patch = 0; ///< Third component, compared before the pre-release label.
        std::string PreRelease;  ///< Suffix after the hyphen, empty for a release.

        /// Reads a manifest version without its build metadata.
        ///
        /// @param text Version string from the manifest.
        /// @return Version used for ordering or no value on a malformed component.
        static std::optional<ModVersion> Parse(std::string_view text);

        /// Compares numeric components first and ranks a release above its pre-releases.
        ///
        /// @param other Version to compare against.
        /// @return Relative precedence, comparing two pre-release labels lexically.
        std::strong_ordering operator<=>(const ModVersion& other) const;
        /// Compares normalized components and pre-release labels.
        ///
        /// @param other Other parsed version.
        /// @return True when only ignored metadata may differ.
        bool operator==(const ModVersion& other) const = default;
    };
}
