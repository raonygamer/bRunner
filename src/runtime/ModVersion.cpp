#include "runtime/ModVersion.hpp"

#include <charconv>
#include <tuple>

namespace brunner::runtime
{
    namespace
    {
        // Reads a number up to the next dot or the end; empty where there is none.
        std::optional<std::uint32_t> number(std::string_view& text, bool dotAfter)
        {
            std::uint32_t value = 0;
            const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
            if (error != std::errc{} || end == text.data())
            {
                return std::nullopt;
            }
            text.remove_prefix(static_cast<std::size_t>(end - text.data()));
            if (dotAfter)
            {
                if (!text.starts_with('.'))
                {
                    return std::nullopt;
                }
                text.remove_prefix(1);
            }
            return value;
        }
    }

    std::optional<ModVersion> ModVersion::parse(std::string_view text)
    {
        text = text.substr(0, text.find('+'));
        const std::size_t hyphen = text.find('-');
        std::string_view core = text.substr(0, hyphen);
        ModVersion version;
        const auto major = number(core, true);
        const auto minor = major ? number(core, true) : std::nullopt;
        const auto patch = minor ? number(core, false) : std::nullopt;
        if (!patch || !core.empty())
        {
            return std::nullopt;
        }
        version.Major = *major;
        version.Minor = *minor;
        version.Patch = *patch;
        if (hyphen != std::string_view::npos)
        {
            version.PreRelease = text.substr(hyphen + 1);
            if (version.PreRelease.empty())
            {
                return std::nullopt;
            }
        }
        return version;
    }

    std::strong_ordering ModVersion::operator<=>(const ModVersion& other) const
    {
        if (const auto order = std::tie(Major, Minor, Patch) <=> std::tie(other.Major, other.Minor, other.Patch); order != 0)
        {
            return order;
        }
        if (PreRelease.empty() != other.PreRelease.empty())
        {
            return PreRelease.empty() ? std::strong_ordering::greater : std::strong_ordering::less;
        }
        return PreRelease <=> other.PreRelease;
    }
}
