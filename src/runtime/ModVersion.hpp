#pragma once

#include <compare>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace brunner::runtime
{
    // A mod's version, as its manifest gives it: major.minor.patch, with a pre-release after
    // a hyphen, which comes before the release, and build metadata after a plus, which does
    // not count. Pre-releases compare as text.
    struct ModVersion
    {
        std::uint32_t Major = 0;
        std::uint32_t Minor = 0;
        std::uint32_t Patch = 0;
        std::string PreRelease;

        static std::optional<ModVersion> parse(std::string_view text);

        std::strong_ordering operator<=>(const ModVersion& other) const;
        bool operator==(const ModVersion& other) const = default;
    };
}
