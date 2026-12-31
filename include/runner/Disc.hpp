#pragma once

#include <cstddef>
#include <functional>
#include <span>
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

        /// Adds a file the title finds on its disc, in place of one the disc holds at the path.
        ///
        /// @param paths Disc-relative names it stands at, as one for each level.
        /// @param compose Makes its bytes, once at most, on the thread that first reads any of the paths. The title's
        ///        may be one, so it should wait for work started earlier rather than start it.
        /// @note Only new opens see a change. Withdraw the paths before unloading the code of @p compose.
        virtual void Provide(std::span<const std::string> paths, std::function<std::vector<std::byte>()> compose) = 0;

        /// Takes files given to Provide off the disc. Those the title has open stay readable.
        ///
        /// @param paths Names given to Provide. Others are ignored.
        /// @note What composes the files is destroyed on return, called or not.
        virtual void Withdraw(std::span<const std::string> paths) = 0;

    protected:
        /// Leaves the mounted image under the host's ownership.
        ~Disc() = default;
    };
}
