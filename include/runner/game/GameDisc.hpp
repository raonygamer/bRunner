#pragma once

#include <runner/Disc.hpp>
#include <runner/Export.hpp>

#include <bjit/Error.hpp>
#include <bjit/guest/Machine.hpp>
#include <bkrnl/DiscImage.hpp>
#include <bkrnl/io/ProvidedFiles.hpp>

#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace runner::game
{
    /// The game's disc, as RunnerOptions::Game gives it: an image of it, or its files extracted, as their folder
    /// or its default.xbe. The kernel reads the game's files from it, and bRunner loads its executable.
    class RUNNER_API GameDisc final : public Disc
    {
    public:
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

        /// @copydoc Disc::Provide
        void Provide(std::span<const std::string> paths, std::function<std::vector<std::byte>()> compose) override;

        /// @copydoc Disc::Withdraw
        void Withdraw(std::span<const std::string> paths) override;

        /// Shares the files added to the disc with the kernel.
        ///
        /// @return The files, which modules may still change while the title runs.
        std::shared_ptr<const bkrnl::ProvidedFiles> GetProvided() const noexcept
        {
            return provided;
        }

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
        /// Files added by modules, looked up before the disc's.
        std::shared_ptr<bkrnl::ProvidedFiles> provided = std::make_shared<bkrnl::ProvidedFiles>();

        /// @param path Requested name on an extracted disc.
        /// @return Matching regular file, or an empty path.
        std::filesystem::path Resolve(std::string_view path) const;

        std::shared_ptr<const bkrnl::DiscImage> image; ///< Mounted filesystem shared with the kernel.
        std::filesystem::path folder;                  ///< Root for disc-relative lookups on an extracted copy.
        std::filesystem::path executable;              ///< Host path selected explicitly or derived from the extracted root.
    };
}
