#include "game/Revision.hpp"

#include "Runner.hpp"

#include <bjit/xbe/XBEImage.hpp>

#include <cstring>

namespace brunner::game
{
    namespace
    {
        // The header's time stamp, at 0x114 in the image header.
        constexpr std::size_t s_TimeDate = 0x114;
        constexpr std::uint32_t s_USATime = 0x43C2A9DF;
        constexpr std::uint32_t s_EuropeTime = 0x43C2A843;
    }

    std::optional<Revision> identify(const bjit::XBEImage& image)
    {
        const auto header = image.headerData();
        if (header.size() < s_TimeDate + sizeof(std::uint32_t))
        {
            return std::nullopt;
        }
        std::uint32_t time;
        std::memcpy(&time, header.data() + s_TimeDate, sizeof(time));
        switch (time)
        {
        case s_USATime:
            return Revision::USA;
        case s_EuropeTime:
            return Revision::Europe;
        default:
            return std::nullopt;
        }
    }

    Address::operator bjit::Address() const noexcept
    {
        return runner().address(Value);
    }
}
