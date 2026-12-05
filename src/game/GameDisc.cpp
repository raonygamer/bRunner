#include "game/GameDisc.hpp"

#include <algorithm>
#include <string>
#include <system_error>

namespace brunner::game
{
    namespace
    {
        bool isExecutable(const std::filesystem::path& path)
        {
            std::string extension = path.extension().string();
            std::ranges::transform(extension, extension.begin(), [](unsigned char c)
            {
                return static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c);
            });
            return extension == ".xbe";
        }
    }

    bjit::Result<GameDisc> GameDisc::open(const std::filesystem::path& game)
    {
        GameDisc disc;
        std::error_code error;
        if (std::filesystem::is_directory(game, error))
        {
            disc.m_Folder = game;
            disc.m_Executable = game / "default.xbe";
            return disc;
        }
        if (isExecutable(game))
        {
            disc.m_Folder = game.parent_path();
            disc.m_Executable = game;
            return disc;
        }
        auto image = bkrnl::DiscImage::open(game);
        if (!image)
        {
            return std::unexpected(std::move(image.error()));
        }
        disc.m_Image = std::move(*image);
        return disc;
    }

    bjit::Result<void> GameDisc::loadExecutable(bjit::Recompiler& recompiler) const
    {
        if (!m_Image)
        {
            return recompiler.loadXBE(m_Executable);
        }
        auto file = m_Image->readFile("default.xbe");
        if (!file)
        {
            return std::unexpected(std::move(file.error()));
        }
        auto executable = bjit::XBEImage::parse(std::move(*file));
        if (!executable)
        {
            return std::unexpected(std::move(executable.error()));
        }
        return recompiler.loadXBE(std::move(*executable));
    }
}
