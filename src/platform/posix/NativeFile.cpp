#include <runner/platform/NativeFile.hpp>

#include <runner/package/Input.hpp>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <linux/magic.h>
#include <stdexcept>
#include <sys/mman.h>
#include <sys/statvfs.h>
#include <sys/vfs.h>
#include <unistd.h>
#include <utility>

namespace runner::platform
{
    namespace
    {
        namespace fs = std::filesystem;

        /// Writes directly to anonymous pages without an intermediate decompressed copy.
        /// @param file Source in the mounted package.
        /// @param descriptor Private descriptor owned by the caller.
        void Fill(const package::Path& file, int descriptor)
        {
            const auto size = file.GetSize();
            if (!size || ftruncate(descriptor, static_cast<off_t>(size)) != 0)
                throw std::runtime_error("Cannot size package memory file");
            void* data = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, descriptor, 0);
            if (data == MAP_FAILED)
                throw std::system_error(errno, std::generic_category(), "Cannot map package member");
            auto unmap = [size](void* address)
            {
                munmap(address, size);
            };
            std::unique_ptr<void, decltype(unmap)> pages(data, unmap);
            package::Input input(file);
            if (!input.read(static_cast<char*>(data), static_cast<std::streamsize>(size)))
                throw std::runtime_error("Cannot read " + file.Describe());
            pages.reset();
            if (fcntl(descriptor, F_ADD_SEALS, F_SEAL_WRITE | F_SEAL_GROW | F_SEAL_SHRINK | F_SEAL_SEAL) < 0)
                throw std::system_error(errno, std::generic_category(), "Cannot seal package memory file");
        }

        /// Creates a private namespace for native library search or filename-sensitive APIs.
        /// @param kind Whether a real file is needed when the consumer calls realpath.
        /// @param size Bytes needed in memory-backed storage when a real filename is required.
        /// @return A new private directory. Named binaries require executable memory-backed storage.
        fs::path MakeDirectory(NativeFile::Kind kind, std::uint64_t size)
        {
            const bool library = kind == NativeFile::Kind::NamedLibrary;
            const bool named = library || kind == NativeFile::Kind::NamedAsset;
            std::error_code error;
            const auto temporary = fs::temp_directory_path(error);
            const char* runtime = std::getenv("XDG_RUNTIME_DIR");
            for (const auto& base : { runtime ? fs::path(runtime) : fs::path{}, temporary, fs::path("/dev/shm") })
            {
                if (!base.is_absolute())
                    continue;
                if (named)
                {
                    struct statfs type{};
                    struct statvfs mount{};
                    if (statfs(base.c_str(), &type) || type.f_type != TMPFS_MAGIC ||
                        statvfs(base.c_str(), &mount) || (library && (mount.f_flag & ST_NOEXEC)) ||
                        mount.f_bavail * mount.f_frsize < size)
                        continue;
                }
                auto folder = (base / "brunner-XXXXXX").string();
                if (mkdtemp(folder.data()))
                    return folder;
            }
            throw std::runtime_error(named ? "No suitable memory filesystem for native file" : "Cannot create native file directory");
        }

        /// @param name File in the selected ABI directory.
        /// @return Whether this file can be a sibling ELF dependency.
        bool IsLibrary(const fs::path& name)
        {
            const auto text = name.string();
            return text.ends_with(".so") || text.contains(".so.");
        }
    }

    /// A single library needs only a descriptor. With siblings, the loader uses
    /// $ORIGIN in a private directory. Only self-locating modules require a real name.
    struct NativeFile::Storage
    {
        fs::path Directory;           ///< Private namespace for native filenames.
        std::vector<int> Descriptors; ///< Anonymous pages live while a consumer can reopen the files.

        /// Removes all descriptor names and drops the private references.
        ~Storage()
        {
            if (!Directory.empty())
            {
                std::error_code error;
                fs::remove_all(Directory, error);
            }
            for (int descriptor : Descriptors)
                close(descriptor);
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
        std::vector<package::Path> files{ source };
        if (kind == Kind::Library || kind == Kind::NamedLibrary)
        {
            for (const auto& sibling : source.GetParent().GetChildren())
            {
                if (sibling != source && IsLibrary(sibling.GetName()) && sibling.IsFile())
                    files.push_back(sibling);
            }
        }
        storage = std::make_shared<Storage>();
        storage->Descriptors.reserve(files.size());
        if (files.size() > 1 || kind != Kind::Library)
        {
            storage->Directory = MakeDirectory(kind, source.GetSize());
            path = storage->Directory / source.GetName();
        }
        for (const auto& file : files)
        {
            if ((kind == Kind::NamedLibrary || kind == Kind::NamedAsset) && file == source)
            {
                file.CopyTo(path);
                fs::permissions(path, fs::perms::owner_read);
                continue;
            }
            const int descriptor = memfd_create("brunner-package", MFD_CLOEXEC | MFD_ALLOW_SEALING);
            if (descriptor < 0)
                throw std::system_error(errno, std::generic_category(), "Cannot create package memory file");
            storage->Descriptors.push_back(descriptor);
            Fill(file, descriptor);
            const auto descriptorPath = fs::path("/proc/self/fd") / std::to_string(descriptor);
            if (storage->Directory.empty())
                path = descriptorPath;
            else
                fs::create_symlink(descriptorPath, storage->Directory / file.GetName());
        }
    }

    const fs::path& NativeFile::GetPath() const noexcept
    {
        return path;
    }
}
