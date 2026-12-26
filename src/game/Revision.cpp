#include <runner/game/Revision.hpp>

#include "Runner.hpp"

#include <bjit/xbe/File.hpp>
#include <bkrnl/DiscImage.hpp>

#include <cstring>
#include <utility>

namespace runner::game
{
    bool IsSupportedImage(const std::filesystem::path& path)
    {
        std::error_code error;
        if (!std::filesystem::is_regular_file(path, error))
            return false;
        auto disc = bkrnl::DiscImage::Open(path);
        if (!disc)
            return false;
        auto file = (*disc)->ReadFile("default.xbe");
        if (!file)
            return false;
        const auto parsed = bjit::xbe::File::Parse(std::move(*file));
        return parsed && Identify(*parsed).has_value();
    }

    namespace
    {
        /// The header's time stamp, at 0x114 in the image header.
        constexpr std::size_t TimeDate = 0x114;
        constexpr std::uint32_t USATime = 0x43C2A9DF;    ///< Timestamp read at offset 0x114 of the USA executable.
        constexpr std::uint32_t EuropeTime = 0x43C2A843; ///< Timestamp read at offset 0x114 of the European executable.
    }

    std::optional<Revision> Identify(const bjit::xbe::File& image)
    {
        const auto header = image.GetHeaderData();
        if (header.size() < TimeDate + sizeof(std::uint32_t))
        {
            return std::nullopt;
        }
        std::uint32_t time;
        std::memcpy(&time, header.data() + TimeDate, sizeof(time));
        switch (time)
        {
        case USATime:
            return Revision::USA;
        case EuropeTime:
            return Revision::Europe;
        default:
            return std::nullopt;
        }
    }

    Address::operator bjit::guest::Address() const noexcept
    {
        return GetRunner().Address(Value);
    }
}
