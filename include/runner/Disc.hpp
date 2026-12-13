#pragma once

#include <string_view>

namespace runner
{
    /// The game's disc, as the title reads it. bRunner's own; modules call it from any thread.
    class Disc
    {
    public:
        /// Looks up a file on the mounted disc using the console's case-insensitive path rules.
        ///
        /// @param path Disc-relative name with either slash separator, such as `Language/Strings/MainUS.bin`.
        /// @return True if the file exists.
        virtual bool Contains(std::string_view path) const = 0;

    protected:
        /// Leaves the mounted image under the host's ownership.
        ~Disc() = default;
    };
}
