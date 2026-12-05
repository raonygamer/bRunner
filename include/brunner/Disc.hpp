#pragma once

#include <string_view>

namespace brunner
{
    // The game's disc, as the title reads it. bRunner's own; modules call it from any
    // thread.
    class Disc
    {
    public:
        // Whether a file is at path, its components '\'- or '/'-separated and matched
        // without regard to case, as the console's file system matches them: as
        // "Language/Strings/MainUS.bin".
        virtual bool contains(std::string_view path) const = 0;

    protected:
        ~Disc() = default;
    };
}
