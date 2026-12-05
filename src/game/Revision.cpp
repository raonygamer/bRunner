#include "game/Revision.hpp"

#include <bjit/xbe/XBEImage.hpp>

#include <array>
#include <atomic>
#include <cstring>

namespace brunner::game
{
    namespace
    {
        // The header's time stamp, at 0x114 in the image header.
        constexpr std::size_t s_TimeDate = 0x114;
        constexpr std::uint32_t s_USATime = 0x43C2A9DF;
        constexpr std::uint32_t s_EuropeTime = 0x43C2A843;

        // The game's code moves by 0x30 from here in the European release.
        constexpr bjit::Address s_CodeMoves = 0x00118460;
        constexpr bjit::Address s_CodeEnd = 0x00217FAC;
        constexpr std::uint32_t s_CodeShift = 0x30;
        // The sections after the code, from DSOUND to .XTLID, move by 0x20.
        constexpr bjit::Address s_SectionsEnd = 0x00587A28;
        constexpr std::uint32_t s_SectionShift = 0x20;

        std::atomic<Revision> s_Selected = Revision::USA;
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

    void select(Revision revision)
    {
        s_Selected.store(revision, std::memory_order_relaxed);
    }

    Revision selected()
    {
        return s_Selected.load(std::memory_order_relaxed);
    }

    USAAddress::operator bjit::Address() const noexcept
    {
        if (selected() == Revision::USA)
        {
            return Value;
        }
        if (Value >= s_CodeMoves && Value < s_CodeEnd)
        {
            return Value + s_CodeShift;
        }
        if (Value >= s_CodeEnd && Value < s_SectionsEnd)
        {
            return Value + s_SectionShift;
        }
        return Value;
    }
}
