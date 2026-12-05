#pragma once

#include <bjit/Memory.hpp>

#include <cstdint>
#include <optional>
#include <string_view>

namespace bjit
{
    class Recompiler;
}

namespace brunner::game
{
    // Finds the title's code by its bytes, in the loaded sections of the image, so that what
    // bRunner changes in the game's code is where it expects. Signatures are in libhat's
    // notation, with ? for each byte that may differ.
    class CodeSearch
    {
    public:
        explicit CodeSearch(const bjit::Recompiler& recompiler) :
            m_Recompiler(recompiler)
        {
        }

        // The address offset bytes into the one match of signature in the image's section;
        // empty, and logged, when there is no match or more than one.
        std::optional<bjit::Address> find(std::string_view section, std::string_view signature, std::int32_t offset = 0) const;

        // Whether the image's loaded code at address is signature.
        bool matches(bjit::Address address, std::string_view signature) const;

    private:
        const bjit::Recompiler& m_Recompiler;
    };
}
