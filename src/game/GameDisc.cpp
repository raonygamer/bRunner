#include "game/GameDisc.hpp"

#include <algorithm>
#include <string>
#include <system_error>

namespace runner::game
{
    namespace
    {
        char lower(char c) noexcept
        {
            return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
        }

        bool sameName(std::string_view a, std::string_view b) noexcept
        {
            return std::ranges::equal(a, b, [](char x, char y)
            {
                return lower(x) == lower(y);
            });
        }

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

    bjit::Result<void> GameDisc::loadExecutable(bjit::guest::Machine& recompiler) const
    {
        if (!m_Image)
        {
            return recompiler.LoadXBE(m_Executable);
        }
        auto file = m_Image->readFile("default.xbe");
        if (!file)
        {
            return std::unexpected(std::move(file.error()));
        }
        auto executable = bjit::xbe::File::Parse(std::move(*file));
        if (!executable)
        {
            return std::unexpected(std::move(executable.error()));
        }
        return recompiler.LoadXBE(std::move(*executable));
    }

    bool GameDisc::contains(std::string_view path) const
    {
        if (m_Image)
        {
            return m_Image->contains(path);
        }
        // The extracted files keep the disc's names, in whatever case they were written.
        std::filesystem::path at = m_Folder;
        std::error_code error;
        while (!path.empty())
        {
            const std::size_t separator = path.find_first_of("\\/");
            const std::string_view component = path.substr(0, separator);
            path = separator == std::string_view::npos ? std::string_view() : path.substr(separator + 1);
            if (component.empty())
            {
                continue;
            }
            std::filesystem::directory_iterator entries(at, error);
            if (error)
            {
                return false;
            }
            const auto found = std::ranges::find_if(entries, [component](const std::filesystem::directory_entry& entry)
            {
                return sameName(entry.path().filename().string(), component);
            });
            if (found == std::filesystem::directory_iterator())
            {
                return false;
            }
            at = found->path();
        }
        return at != m_Folder && std::filesystem::is_regular_file(at, error);
    }
}
