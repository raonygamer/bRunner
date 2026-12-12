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
    // The game's disc, as RunnerOptions::Game gives it: an image of it, or its files
    // extracted, as their folder or its default.xbe. The kernel reads the game's files from
    // it, and bRunner loads its executable.
    class GameDisc final : public Disc
    {
    public:
        // An image is any file but an .xbe; its directories are read here.
        static bjit::Result<GameDisc> open(const std::filesystem::path& game);

        // Loads default.xbe into recompiler.
        bjit::Result<void> loadExecutable(bjit::guest::Machine& recompiler) const;

        bool contains(std::string_view path) const override;

        // The image, where the disc is one.
        const std::shared_ptr<const bkrnl::DiscImage>& image() const noexcept
        {
            return m_Image;
        }

        // The folder of the extracted files, where the disc is not an image.
        const std::filesystem::path& folder() const noexcept
        {
            return m_Folder;
        }

    private:
        std::shared_ptr<const bkrnl::DiscImage> m_Image;
        std::filesystem::path m_Folder;
        std::filesystem::path m_Executable;
    };
}
