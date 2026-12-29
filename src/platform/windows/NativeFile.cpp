#include <runner/platform/NativeFile.hpp>

#include <algorithm>
#include <cctype>
#include <random>
#include <stdexcept>

namespace runner::platform
{
    namespace
    {
        namespace fs = std::filesystem;

        /// @param file Entry in the Windows ABI directory.
        /// @return Whether the loader may need the file beside its module.
        bool IsLibrary(const package::Path& file)
        {
            std::string suffix = file.GetName().extension().string();
            std::ranges::transform(suffix, suffix.begin(), [](unsigned char c)
            {
                return static_cast<char>(std::tolower(c));
            });
            return suffix == ".dll";
        }

    }

    /// LoadLibraryEx requires real filenames, which are removed after unloading.
    struct NativeFile::Storage
    {
        fs::path Directory; ///< Unique directory owned by this native view alone.

        /// Reserves a directory without opening any pre-existing files.
        Storage()
        {
            std::random_device random;
            for (int attempt = 0; attempt < 8; ++attempt)
            {
                Directory = fs::temp_directory_path() / ("brunner-" + std::to_string(random()) + "-" + std::to_string(random()));
                if (fs::create_directory(Directory))
                    return;
            }
            throw std::runtime_error("Cannot reserve a native package directory");
        }

        /// Removes only files prepared in this instance's own directory.
        ~Storage()
        {
            std::error_code error;
            fs::remove_all(Directory, error);
        }
    };

    NativeFile::NativeFile(const package::Path& source, Kind kind)
    {
        if (!source.IsArchived())
        {
            path = fs::absolute(source.GetPath());
            return;
        }
        if (!source.IsFile())
            throw std::runtime_error("Missing " + source.Describe());
        storage = std::make_shared<Storage>();
        path = storage->Directory / source.GetName();
        source.CopyTo(path);
        if (kind == Kind::Library || kind == Kind::NamedLibrary)
        {
            for (const auto& sibling : source.GetParent().GetChildren())
            {
                if (sibling != source && IsLibrary(sibling) && sibling.IsFile())
                    sibling.CopyTo(storage->Directory / sibling.GetName());
            }
        }
    }

    const fs::path& NativeFile::GetPath() const noexcept
    {
        return path;
    }
}
