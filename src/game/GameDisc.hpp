#pragma once

#include <runner/Disc.hpp>

#include <bjit/Error.hpp>
#include <bjit/guest/Machine.hpp>
#include <bkrnl/DiscImage.hpp>

#include <filesystem>
#include <memory>
#include <string_view>

namespace runner::game
{
    /// The game's disc, as RunnerOptions::Game gives it: an image of it, or its files extracted, as their folder
    /// or its default.xbe. The kernel reads the game's files from it, and bRunner loads its executable.
    class GameDisc final : public Disc
    {
    public:
        /// @param path User-selected disc image.
        /// @return Whether default.xbe belongs to a known BLACK revision.
        static bool IsSupportedImage(const std::filesystem::path& path);

        /// Selects extracted files or mounts an image without starting the title.
        ///
        /// @param game Directory, executable or image selected at startup.
        /// @return The disc source or a mount error for an unreadable image.
        static bjit::Result<GameDisc> Open(const std::filesystem::path& game);

        /// Reads the selected XBE and maps it in the guest.
        ///
        /// @param machine Machine that will run the executable.
        /// @return Success or the first read, parse or load error.
        bjit::Result<void> LoadExecutable(bjit::guest::Machine& machine) const;

        /// @copydoc Disc::Contains
        bool Contains(std::string_view path) const override;

        /// @copydoc Disc::ReadFile
        std::vector<std::byte> ReadFile(std::string_view path) const override;

        /// @copydoc Disc::ListFiles
        std::vector<std::string> ListFiles() const override;

        /// Shares the mounted image with the kernel.
        ///
        /// @return A borrowed reference to the image handle, empty for extracted files.
        const std::shared_ptr<const bkrnl::DiscImage>& GetImage() const noexcept
        {
            return image;
        }

        /// Locates the root used for host file access.
        ///
        /// @return Directory containing the extracted title or an empty path for an image.
        const std::filesystem::path& GetFolder() const noexcept
        {
            return folder;
        }

    private:
        /// @param path Requested name on an extracted disc.
        /// @return Matching regular file, or an empty path.
        std::filesystem::path Resolve(std::string_view path) const;

        std::shared_ptr<const bkrnl::DiscImage> image; ///< Mounted filesystem shared with the kernel.
        std::filesystem::path folder;                  ///< Root for disc-relative lookups on an extracted copy.
        std::filesystem::path executable;              ///< Host path selected explicitly or derived from the extracted root.
    };
}
