#include <runner/runtime/ModVersion.hpp>

#include <charconv>
#include <tuple>

/// Discovery and startup of the mod responsible for loading other mods.
namespace runner::runtime
{
    namespace
    {
        /// Consumes one unsigned component of a manifest version.
        ///
        /// @param text Unconsumed suffix of the version.
        /// @param dotAfter Whether a period must follow this number.
        /// @return The component or no value on overflow or a missing number or separator.
        std::optional<std::uint32_t> Number(std::string_view& text, bool dotAfter)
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

    std::optional<ModVersion> ModVersion::Parse(std::string_view text)
    {
        text = text.substr(0, text.find('+'));
        const std::size_t hyphen = text.find('-');
        std::string_view core = text.substr(0, hyphen);
        ModVersion version;
        const auto major = Number(core, true);
        const auto minor = major ? Number(core, true) : std::nullopt;
        const auto patch = minor ? Number(core, false) : std::nullopt;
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
