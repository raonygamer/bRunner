#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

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

        /// Reads one file through the mounted disc, retaining the disc's path and case rules.
        /// @param path Disc-relative name.
        /// @return Owned contents, empty on failure or for an empty file.
        virtual std::vector<std::byte> ReadFile(std::string_view path) const = 0;

        /// Lists regular files on the mounted image or extracted disc without reading them.
        ///
        /// @return Disc-relative paths with slash separators, in unspecified order.
        virtual std::vector<std::string> ListFiles() const = 0;

    protected:
        /// Leaves the mounted image under the host's ownership.
        ~Disc() = default;
    };
}
