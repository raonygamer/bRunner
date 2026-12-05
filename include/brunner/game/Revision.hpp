#pragma once

#include <brunner/Export.hpp>

#include <brunner/RunnerContext.hpp>

#include <bjit/Memory.hpp>

#include <concepts>
#include <optional>

namespace bjit
{
    class XBEImage;
}

// bRunner names the game's functions and data by their addresses in the USA release; the
// release being run, the runner's, maps them to its own: see releaseAddress.
namespace brunner::game
{
    // The release of BLACK the image is, by the time its header was built; none for
    // another executable.
    BRUNNER_API std::optional<Revision> identify(const bjit::XBEImage& image);

    // What the USA release has at Value, in the release being run.
    struct BRUNNER_API Address
    {
        bjit::Address Value;

        // Valid once the runner's release is set.
        operator bjit::Address() const noexcept;

        template <std::integral T>
        constexpr Address operator+(T offset) const noexcept
        {
            return { static_cast<bjit::Address>(Value + offset) };
        }
    };
}
