#include <runner/package/Archive.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <limits>
#include <set>
#include <stdexcept>
#include <utility>

namespace runner::package
{
    namespace
    {
        namespace fs = std::filesystem;

        /// Limit allocations made before miniz exposes the central directory to the caller.
        /// @param opaque Index budget during initialization, null for later fixed-size decoders.
        /// @param items Requested number of elements.
        /// @param size Size of each element.
        /// @return Whether the allocation fits.
        bool Reserve(void* opaque, std::size_t items, std::size_t size)
        {
            if (!opaque)
                return true;
            auto& remaining = *static_cast<std::size_t*>(opaque);
            if (size && items > remaining / size)
                return false;
            remaining -= items * size;
            return true;
        }

        /// Checks a path component against Windows device names on every host.
        ///
        /// @param name Single filename component from a portable package.
        /// @return True for reserved names even with an extension.
        bool IsReserved(std::string name)
        {
            name.resize(std::min(name.find('.'), name.size()));
            while (!name.empty() && name.back() == ' ')
            {
                name.pop_back();
            }
            std::ranges::transform(name, name.begin(), [](unsigned char c)
            {
                return static_cast<char>(std::toupper(c));
            });
            if (name == "CON" || name == "AUX" || name == "PRN" || name == "NUL" || name == "CONIN$" || name == "CONOUT$")
            {
                return true;
            }
            if (!name.starts_with("COM") && !name.starts_with("LPT"))
            {
                return false;
            }
            const std::string suffix = name.substr(3);
            return (suffix.size() == 1 && std::isdigit(static_cast<unsigned char>(suffix[0]))) || suffix == "\xc2\xb9" || suffix == "\xc2\xb2" || suffix == "\xc2\xb3";
        }

        /// Rejects names that could resolve outside a package or alias a device on another host.
        /// @param name UTF-8 member name from the central directory.
        /// @param directory Whether the name can end with a slash.
        /// @return A portable relative path.
        fs::path MemberName(std::string name, bool directory)
        {
            std::ranges::replace(name, '\\', '/');
            if (directory && name.ends_with('/'))
            {
                name.pop_back();
            }
            const std::filesystem::path path(std::u8string(name.begin(), name.end()));
            const bool unsafe = path.empty() || path.has_root_path() || name.find_first_of(":*?\"<>|") != std::string::npos || std::ranges::any_of(name, [](unsigned char c)
            {
                return c < 32;
            });
            if (unsafe)
            {
                throw std::runtime_error("Invalid archive path");
            }
            for (const std::filesystem::path& component : path)
            {
                const std::u8string part = component.u8string();
                if (part.empty() || part == u8".." || part.back() == u8'.' || part.back() == u8' ' || IsReserved(std::string(part.begin(), part.end())))
                {
                    throw std::runtime_error("Invalid archive path");
                }
            }
            return path;
        }

        /// @param bytes Little-endian ZIP header word.
        /// @return Decoded field value.
        std::uint16_t Word(const unsigned char* bytes)
        {
            return static_cast<std::uint16_t>(bytes[0] | bytes[1] << 8);
        }
    }

    Path Archive::Mount(const Path& source, Budget& budget, bool verify)
    {
        auto mount = std::make_shared<Archive>(source, budget);
        if (verify)
            mount->Validate();
        return Path(std::move(mount), {});
    }

    Archive::Archive(Path source, Budget& budget) :
        file(std::move(source)),
        stream(file)
    {
        const auto size = file.GetSize();
        if (!stream || !size || size > budget.Bytes)
        {
            throw std::runtime_error("Invalid archive size");
        }
        zip.m_pAlloc_opaque = &budget.Index;
        zip.m_pAlloc = [](void* opaque, std::size_t items, std::size_t bytes) -> void*
        {
            return Reserve(opaque, items, bytes) ? miniz_def_alloc_func(nullptr, items, bytes) : nullptr;
        };
        zip.m_pRealloc = [](void* opaque, void* data, std::size_t items, std::size_t bytes) -> void*
        {
            return Reserve(opaque, items, bytes) ? miniz_def_realloc_func(nullptr, data, items, bytes) : nullptr;
        };
        zip.m_pRead = [](void* context, mz_uint64 offset, void* out, std::size_t length) -> std::size_t
        {
            return static_cast<Archive*>(context)->Read(offset, out, length);
        };
        zip.m_pIO_opaque = this;
        if (!mz_zip_reader_init(&zip, size, MZ_ZIP_FLAG_DO_NOT_SORT_CENTRAL_DIRECTORY))
        {
            throw std::runtime_error("Cannot read ZIP directory");
        }
        try
        {
            zip.m_pAlloc_opaque = nullptr;
            Index(budget);
        }
        catch (...)
        {
            mz_zip_reader_end(&zip);
            throw;
        }
    }

    Archive::~Archive()
    {
        mz_zip_reader_end(&zip);
    }

    void Archive::Index(Budget& budget)
    {
        if (zip.m_total_files > budget.Records)
            throw std::runtime_error("Too many archive entries");
        std::set<std::u8string> exact;
        entries.emplace(fs::path{}, Entry{});
        for (mz_uint index = 0; index < zip.m_total_files; ++index)
        {
            mz_zip_archive_file_stat info;
            if (!mz_zip_reader_file_stat(&zip, index, &info) || info.m_is_encrypted || !info.m_is_supported)
                throw std::runtime_error("Unsupported ZIP member");
            const auto kind = (info.m_external_attr >> 16) & 0170000u;
            if (kind && kind != (info.m_is_directory ? 0040000u : 0100000u))
                throw std::runtime_error("Only files and directories are allowed");
            if (info.m_uncomp_size > budget.Bytes || (info.m_is_directory && info.m_uncomp_size) ||
                (info.m_method == 0 && info.m_comp_size != info.m_uncomp_size))
                throw std::runtime_error("Invalid archive member size");
            budget.Bytes -= info.m_uncomp_size;
            const auto size = mz_zip_reader_get_filename(&zip, index, nullptr, 0);
            if (size < 2 || size > 32768)
                throw std::runtime_error("Invalid archive path length");
            std::string name(size, '\0');
            if (mz_zip_reader_get_filename(&zip, index, name.data(), size) != size)
                throw std::runtime_error("Cannot read archive path");
            name.pop_back();
            const fs::path path = MemberName(std::move(name), info.m_is_directory);
            fs::path prefix;
            std::size_t depth = 0;
            for (const auto& part : path)
            {
                if (++depth > 64)
                    throw std::runtime_error("Too many archive directories");
                prefix /= part;
                auto [position, added] = entries.try_emplace(prefix);
                Entry& entry = position->second;
                if (added)
                {
                    auto key = prefix.generic_u8string();
                    if (!budget.Records || key.size() > budget.Names)
                        throw std::runtime_error("Oversized ZIP directory");
                    --budget.Records;
                    budget.Names -= key.size();
                    std::ranges::transform(key, key.begin(), [](unsigned char c)
                    {
                        return static_cast<char8_t>(std::tolower(c));
                    });
                    if (!exact.insert(std::move(key)).second)
                        throw std::runtime_error("Ambiguous or oversized ZIP directory");
                }
                if (prefix == path)
                {
                    if (!added && (entry.Explicit || !info.m_is_directory))
                        throw std::runtime_error("Duplicate archive member");
                    entry = { index, info.m_local_header_ofs, info.m_uncomp_size, info.m_crc32, info.m_is_directory != 0, info.m_method == MZ_DEFLATED, true };
                }
                else if (!entry.Directory)
                {
                    throw std::runtime_error("File used as an archive directory");
                }
            }
        }
    }

    const Path& Archive::GetFile() const noexcept
    {
        return file;
    }

    const Archive::Entry* Archive::Find(const fs::path& path) const
    {
        const auto at = entries.find(path);
        return at == entries.end() ? nullptr : &at->second;
    }

    std::vector<fs::path> Archive::GetChildren(const fs::path& folder) const
    {
        std::vector<fs::path> children;
        for (auto it = entries.upper_bound(folder); it != entries.end(); ++it)
        {
            const auto& path = it->first;
            if (std::mismatch(folder.begin(), folder.end(), path.begin(), path.end()).first != folder.end())
                break;
            if (path.parent_path() == folder)
                children.push_back(path);
        }
        return children;
    }

    std::uint64_t Archive::GetOffset(const Entry& entry)
    {
        std::array<unsigned char, 30> header;
        if (Read(entry.Header, header.data(), header.size()) != header.size() || Word(header.data()) != 0x4b50 ||
            Word(header.data() + 2) != 0x0403 || Word(header.data() + 8) != 0)
            throw std::runtime_error("Invalid stored file header");
        const auto offset = entry.Header + header.size() + Word(header.data() + 26) + Word(header.data() + 28);
        if (offset > zip.m_central_directory_file_ofs || entry.Size > zip.m_central_directory_file_ofs - offset)
            throw std::runtime_error("Invalid stored file range");
        return offset;
    }

    std::size_t Archive::Read(std::uint64_t offset, void* destination, std::size_t count)
    {
        if (offset > std::numeric_limits<std::streamoff>::max() || count > std::numeric_limits<std::streamsize>::max())
            return 0;
        const std::lock_guard lock(mutex);
        stream.clear();
        const auto position = static_cast<std::streamoff>(offset);
        if (stream.tellg() != position)
            stream.seekg(position);
        stream.read(static_cast<char*>(destination), static_cast<std::streamsize>(count));
        return static_cast<std::size_t>(stream.gcount());
    }

    mz_zip_archive Archive::GetReader() const noexcept
    {
        return zip;
    }

    void Archive::Validate() const
    {
        auto reader = GetReader();
        for (const auto& [path, entry] : entries)
        {
            if (!entry.Directory && !mz_zip_validate_file(&reader, entry.Index, 0))
                throw std::runtime_error("Damaged package entry: " + path.string());
        }
    }
}
