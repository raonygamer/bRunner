#pragma once

#include <bjit/Memory.hpp>

#include <concepts>
#include <optional>

namespace bjit
{
    class XBEImage;
}

// BLACK shipped twice, in the USA and in Europe, with nearly the same executable. bRunner
// names the game's functions and data by their addresses in the USA release; the release
// being run maps them to its own.
namespace brunner::game
{
    enum class Revision
    {
        USA,
        Europe,
    };

    // The release of BLACK the image is, by the time its header was built; none for
    // another executable.
    std::optional<Revision> identify(const bjit::XBEImage& image);

    // Chooses the release that USAAddress maps to: once, before the title runs.
    void select(Revision revision);
    Revision selected();

    // Where the release being run has what the USA release has at Value. The European
    // release has the same code and data, moved: the game's code by 0x30 from 0x118460,
    // past a few front-end functions it changed, and each other section with the section,
    // by 0x20. It reorders some of the game's vtables in .rdata (0x284290 to 0x285700) and
    // changes the code of a few functions (0x118390 to 0x118460, 0x11A2C0, 0x11BAF0 and the
    // language's setup at 0x1F8100); nothing named is there.
    struct USAAddress
    {
        bjit::Address Value;

        // Valid once a release is selected.
        operator bjit::Address() const noexcept;

        template <std::integral T>
        constexpr USAAddress operator+(T offset) const noexcept
        {
            return { static_cast<bjit::Address>(Value + offset) };
        }
    };
}
