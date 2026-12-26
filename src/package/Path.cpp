#include <runner/package/Path.hpp>

#include "Archive.hpp"

#include <runner/Log.hpp>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <stdexcept>
#include <utility>

namespace runner::package
{
    namespace
    {
        namespace fs = std::filesystem;

        /// @param file Physical file or nested member name.
        /// @return Last filename suffix for case-insensitive container selection.
        std::string Extension(const std::filesystem::path& file)
        {
            std::string extension = file.extension().string();
            std::ranges::transform(extension, extension.begin(), [](unsigned char c)
            {
                return static_cast<char>(std::tolower(c));
            });
            return extension;
        }
    }

    Path::Path(std::filesystem::path file) :
        path(std::move(file))
    {
    }

    Path::Path(const char* file) :
        path(file)
    {
    }

    Path::Path(std::shared_ptr<Archive> mount, std::filesystem::path entry) :
        archive(std::move(mount)),
        path(std::move(entry))
    {
    }

    Path Path::operator/(const std::filesystem::path& child) const
    {
        if (child.has_root_path() || std::ranges::contains(child, std::filesystem::path("..")))
            throw std::invalid_argument("Expected a relative package path");
        if (child.empty())
            return *this;
        return Path(archive, path / child);
    }

    bool Path::operator==(const Path& other) const
    {
        return path == other.path && (archive == other.archive ||
                                      (archive && other.archive && archive->GetFile() == other.archive->GetFile()));
    }

    bool Path::IsEmpty() const noexcept
    {
        return !archive && path.empty();
    }

    bool Path::IsArchived() const noexcept
    {
        return archive != nullptr;
    }

    bool Path::IsFile() const
    {
        if (archive)
        {
            const auto* entry = archive->Find(path);
            return entry && !entry->Directory;
        }
        std::error_code error;
        return fs::is_regular_file(path, error);
    }

    bool Path::IsDirectory() const
    {
        if (archive)
        {
            const auto* entry = archive->Find(path);
            return entry && entry->Directory;
        }
        std::error_code error;
        return fs::is_directory(path, error);
    }

    std::uint64_t Path::GetSize() const
    {
        if (archive)
        {
            const auto* entry = archive->Find(path);
            return entry ? entry->Size : 0;
        }
        std::error_code error;
        const auto size = fs::file_size(path, error);
        return error ? 0 : size;
    }

    const std::filesystem::path& Path::GetSource() const noexcept
    {
        return archive ? archive->GetFile().GetSource() : path;
    }

    std::optional<Range> Path::GetRange() const
    {
        if (!archive)
        {
            if (!IsFile())
                return std::nullopt;
            return Range{ path, 0, GetSize() };
        }
        const auto* entry = archive->Find(path);
        if (!entry || entry->Directory || entry->Deflated)
            return std::nullopt;
        auto range = archive->GetFile().GetRange();
        if (range)
        {
            range->Offset += archive->GetOffset(*entry);
            range->Size = entry->Size;
        }
        return range;
    }

    std::filesystem::path Path::GetName() const
    {
        if (archive && path.empty())
            return archive->GetFile().GetName();
        return path.filename();
    }

    const std::filesystem::path& Path::GetPath() const noexcept
    {
        return path;
    }

    Path Path::GetParent() const
    {
        return Path(archive, path.parent_path());
    }

    std::string Path::Describe() const
    {
        if (archive)
            return archive->GetFile().Describe() + "!/" + path.generic_string();
        return path.string();
    }

    std::vector<Path> Path::GetChildren() const
    {
        std::vector<Path> children;
        if (archive)
        {
            for (auto& name : archive->GetChildren(path))
                children.push_back(Path(archive, std::move(name)));
        }
        else
        {
            std::error_code error;
            for (fs::directory_iterator it(path, error), end; !error && it != end; it.increment(error))
                children.emplace_back(it->path());
        }
        return children;
    }

    Path Path::OpenArchive(std::uint64_t limit) const
    {
        Archive::Budget budget{ limit };
        return Archive::Mount(*this, budget, false);
    }

    void Path::CopyTo(const std::filesystem::path& destination) const
    {
        Input input(*this);
        if (!input || !IsFile())
            throw std::runtime_error("Cannot read " + Describe());
        const auto bytes = static_cast<std::streamoff>(GetSize());
        std::ofstream output(destination, std::ios::binary | std::ios::noreplace);
        if (!output)
            throw std::runtime_error("Cannot create " + destination.string());
        if (bytes)
            output << input.rdbuf();
        const auto copied = output.tellp();
        output.close();
        if (!output || copied != bytes)
        {
            std::error_code ignored;
            fs::remove(destination, ignored);
            throw std::runtime_error("Cannot copy " + Describe());
        }
    }

    std::vector<Path> Open(const std::filesystem::path& file, bool verify)
    {
        Archive::Budget budget{ 16ull << 30 };
        const auto kind = Extension(file);
        if (kind != ".bmod" && kind != ".bpack")
            throw std::runtime_error("Choose a .bmod or .bpack file");
        const auto root = Archive::Mount(file, budget, verify);
        if (kind == ".bmod")
            return { root };
        std::vector<Path> mods;
        std::vector<Path> folders{ root };
        while (!folders.empty())
        {
            auto children = folders.back().GetChildren();
            folders.pop_back();
            for (auto& entry : children)
            {
                if (entry.IsDirectory())
                {
                    folders.push_back(std::move(entry));
                    continue;
                }
                if (Extension(entry.GetName()) != ".bmod")
                    throw std::runtime_error("Expected .bmod in pack");
                if (mods.size() >= 1024)
                    throw std::runtime_error("Too many packages in pack");
                mods.push_back(Archive::Mount(entry, budget, verify));
            }
        }
        if (mods.empty())
            throw std::runtime_error("Package contains no mods");
        return mods;
    }

    std::vector<Path> Discover(const std::filesystem::path& folder)
    {
        std::vector<Path> result;
        for (auto& item : Path(folder).GetChildren())
        {
            try
            {
                if (item.IsDirectory())
                {
                    if (item.GetName() != "bundled" && (item / "mod.json").IsFile())
                        result.push_back(std::move(item));
                    continue;
                }
                const auto kind = Extension(item.GetName());
                if ((kind == ".bmod" || kind == ".bpack") && item.IsFile())
                {
                    for (auto& mod : Open(item.GetSource()))
                        result.push_back(std::move(mod));
                }
            }
            catch (const std::exception& error)
            {
                LogLine("mods: {}: {}", item.Describe(), error.what());
            }
        }
        return result;
    }
}
