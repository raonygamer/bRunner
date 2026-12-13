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
        static bjit::Result<GameDisc> Open(const std::filesystem::path& game);

        // Loads default.xbe into machine.
        bjit::Result<void> LoadExecutable(bjit::guest::Machine& machine) const;

        bool Contains(std::string_view path) const override;

        // The image, where the disc is one.
        const std::shared_ptr<const bkrnl::DiscImage>& GetImage() const noexcept
        {
            return image;
        }

        // The folder of the extracted files, where the disc is not an image.
        const std::filesystem::path& GetFolder() const noexcept
        {
            return folder;
        }

    private:
        std::shared_ptr<const bkrnl::DiscImage> image;
        std::filesystem::path folder;
        std::filesystem::path executable;
    };
}
