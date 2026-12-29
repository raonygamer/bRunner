#pragma once

#include <runner/Export.hpp>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

/// Read-only package files, loose or inside ZIP archives.
namespace runner::package
{
    class Archive;
    class Input;

    /// Maximum expanded bytes shared by a pack and its members unless the caller supplies a tighter limit.
    inline constexpr std::uint64_t DefaultArchiveLimit = 16ull << 30;

    /// A contiguous region within a file, usable by platform loaders supporting offsets.
    struct Range
    {
        std::filesystem::path File; ///< Physical file backing this view.
        std::uint64_t Offset;       ///< First byte of the region in the file.
        std::uint64_t Size;         ///< Number of bytes in this region.
    };

    /// A location in an installation. Copies keep their containing archives open.
    /// Use filesystem paths for writable data and package paths for immutable content.
    class RUNNER_API Path
    {
    public:
        /// Creates an unset location.
        Path() = default;
        /// @param file Ordinary file or directory on the host.
        Path(std::filesystem::path file);
        /// @param file Native filename supplied by a launcher or a command-line argument.
        Path(const char* file);

        /// Selects an entry relative to this folder.
        /// @param child Relative filename or subdirectory.
        /// @return The resulting location in the same package.
        Path operator/(const std::filesystem::path& child) const;
        /// @param other Installation location to compare.
        /// @return Whether both locations refer to the same path, including nesting.
        bool operator==(const Path& other) const;
        /// @return Whether no location is set.
        bool IsEmpty() const noexcept;
        /// @return Whether this location is inside an archive.
        bool IsArchived() const noexcept;
        /// @return Whether an ordinary file exists at this location.
        bool IsFile() const;
        /// @return Whether a directory exists, including implicit ZIP directories.
        bool IsDirectory() const;
        /// @return Length in bytes after decompression, or zero for an unavailable file.
        std::uint64_t GetSize() const;
        /// @return The physical container, or the path itself for loose files.
        const std::filesystem::path& GetSource() const noexcept;
        /// @return Contiguous bytes when no layer needs decompression.
        std::optional<Range> GetRange() const;
        /// @return Final component, without containing directories.
        std::filesystem::path GetName() const;
        /// @return Path within the immediate archive, or the native path for a loose file.
        const std::filesystem::path& GetPath() const noexcept;
        /// @return The parent within the same archive, staying at the root for a mounted archive.
        Path GetParent() const;
        /// @return Location for diagnostics, including every enclosing package name.
        std::string Describe() const;
        /// @return Immediate children without decoding file contents.
        std::vector<Path> GetChildren() const;
        /// Opens this ZIP file as a virtual directory. Throws on invalid names, links or structure.
        /// @param limit Maximum size of the file and its expanded entries.
        /// @return Root directory of the new mount.
        Path OpenArchive(std::uint64_t limit = DefaultArchiveLimit) const;
        /// Streams this file into a new ordinary file, throwing on an existing destination or short copy.
        /// @param destination New file in a directory owned by the caller.
        void CopyTo(const std::filesystem::path& destination) const;

    private:
        friend class Input;
        friend class Archive;
        /// @param mount Read-only archive containing the entry.
        /// @param entry Normalized path from its root.
        Path(std::shared_ptr<Archive> mount, std::filesystem::path entry);

        std::shared_ptr<Archive> archive; ///< Shared directory index, empty for host files.
        std::filesystem::path path;       ///< Native location or member relative to the mount.
    };

    /// Opens a .bmod or .bpack, optionally validating all data before import.
    /// @param file Complete package in its original format.
    /// @param verify Check content and aggregate sizes in addition to the index.
    /// @return One root per mod, throwing on a malformed container.
    RUNNER_API std::vector<Path> Open(const std::filesystem::path& file, bool verify = false);

    /// Lists loose mods and mounted archives in one installation directory.
    /// @param folder Directory to scan without following other installation roots.
    /// @return Candidate roots. Damaged archives are logged and skipped independently.
    RUNNER_API std::vector<Path> Discover(const std::filesystem::path& folder);
}
