#include "game/GameDisc.hpp"
#include <runner/game/Revision.hpp>

#include <algorithm>
#include <fstream>
#include <string>
#include <system_error>
#include <utility>

namespace runner::game
{
    namespace
    {
        /// Folds a disc filename byte without consulting the host locale.
        ///
        /// @param c Character from a path component.
        /// @return Lowercase ASCII or the unchanged byte.
        char Lower(char c) noexcept
        {
            return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
        }

        /// Compares extracted filenames using console case rules.
        ///
        /// @param a Requested path component.
        /// @param b Directory entry on the host.
        /// @return True for equal lengths and matching bytes after ASCII folding.
        bool SameName(std::string_view a, std::string_view b) noexcept
        {
            return std::ranges::equal(a, b, [](char x, char y)
            {
                return Lower(x) == Lower(y);
            });
        }

        /// Checks the extension before trying to mount an image.
        ///
        /// @param path Path supplied for the game.
        /// @return True for an XBE extension in any ASCII case.
        bool IsExecutable(const std::filesystem::path& path)
        {
            std::string extension = path.extension().string();
            std::ranges::transform(extension, extension.begin(), [](unsigned char c)
            {
                return static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c);
            });
            return extension == ".xbe";
        }
    }

    bool GameDisc::IsSupportedImage(const std::filesystem::path& path)
    {
        std::error_code error;
        if (!std::filesystem::is_regular_file(path, error))
            return false;
        auto disc = bkrnl::DiscImage::Open(path);
        if (!disc)
            return false;
        auto file = (*disc)->ReadFile("default.xbe");
        if (!file)
            return false;
        const auto parsed = bjit::xbe::File::Parse(std::move(*file));
        return parsed && Identify(*parsed).has_value();
    }

    bjit::Result<GameDisc> GameDisc::Open(const std::filesystem::path& game)
    {
        GameDisc disc;
        std::error_code error;
        if (std::filesystem::is_directory(game, error))
        {
            disc.folder = game;
            disc.executable = game / "default.xbe";
            return disc;
        }
        if (IsExecutable(game))
        {
            disc.folder = game.parent_path();
            disc.executable = game;
            return disc;
        }
        auto image = bkrnl::DiscImage::Open(game);
        if (!image)
        {
            return std::unexpected(std::move(image.error()));
        }
        disc.image = std::move(*image);
        return disc;
    }

    bjit::Result<void> GameDisc::LoadExecutable(bjit::guest::Machine& machine) const
    {
        if (!image)
        {
            return machine.LoadXBE(executable);
        }
        auto file = image->ReadFile("default.xbe");
        if (!file)
        {
            return std::unexpected(std::move(file.error()));
        }
        auto parsed = bjit::xbe::File::Parse(std::move(*file));
        if (!parsed)
        {
            return std::unexpected(std::move(parsed.error()));
        }
        return machine.LoadXBE(std::move(*parsed));
    }

    bool GameDisc::Contains(std::string_view path) const
    {
        if (image)
        {
            return image->Contains(path);
        }
        return !Resolve(path).empty();
    }

    std::vector<std::byte> GameDisc::ReadFile(std::string_view path) const
    {
        if (image)
        {
            auto file = image->ReadFile(path);
            if (file)
                return std::move(*file);
            return {};
        }
        const auto name = Resolve(path);
        if (name.empty())
            return {};
        std::ifstream file(name, std::ios::binary | std::ios::ate);
        const std::streamoff length = file.tellg();
        if (length <= 0 || !std::in_range<std::size_t>(length) || !std::in_range<std::streamsize>(length))
            return {};
        std::vector<std::byte> bytes(static_cast<std::size_t>(length));
        file.seekg(0);
        if (!file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(length)))
            return {};
        return bytes;
    }

    std::vector<std::string> GameDisc::ListFiles() const
    {
        if (image)
        {
            return image->ListFiles();
        }
        std::vector<std::string> paths;
        std::error_code error;
        for (std::filesystem::recursive_directory_iterator it(folder, std::filesystem::directory_options::skip_permission_denied, error), end; !error && it != end; it.increment(error))
        {
            if (std::filesystem::is_regular_file(it->symlink_status(error)))
            {
                paths.push_back(it->path().lexically_relative(folder).generic_string());
            }
        }
        return paths;
    }

    std::filesystem::path GameDisc::Resolve(std::string_view path) const
    {
        // The extracted files keep the disc's names, in whatever case they were written.
        std::filesystem::path at = folder;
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
            if (component == "." || component == "..")
                return {};
            std::filesystem::directory_iterator entries(at, error);
            if (error)
            {
                return {};
            }
            const auto found = std::ranges::find_if(entries, [component](const std::filesystem::directory_entry& entry)
            {
                return SameName(entry.path().filename().string(), component);
            });
            if (found == std::filesystem::directory_iterator())
            {
                return {};
            }
            at = found->path();
        }
        if (at != folder && std::filesystem::is_regular_file(at, error))
            return at;
        return {};
    }
}
