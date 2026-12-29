#pragma once

#include <runner/Export.hpp>

#include <runner/package/Input.hpp>

#include <miniz.h>

#include <map>
#include <mutex>

namespace runner::package
{
    /// Immutable ZIP directory shared by every open member, including nested packages.
    class RUNNER_API Archive
    {
    public:
        /// File offsets are relative to this archive, even inside a pack.
        struct Entry
        {
            std::uint32_t Index = 0;  ///< Central directory ordinal for miniz.
            std::uint64_t Header = 0; ///< Local file header for a stored entry.
            std::uint64_t Size = 0;   ///< Size of the uncompressed contents.
            std::uint32_t CRC = 0;    ///< Expected checksum of the uncompressed file.
            bool Directory = true;    ///< Explicit or implicit folder.
            bool Deflated = false;    ///< Whether bytes need decompression.
            bool Explicit = false;    ///< A central directory record exists for this entry.
        };

        /// Shared ceilings for the outer directory and every member package in a pack.
        struct Budget
        {
            std::uint64_t Bytes = DefaultArchiveLimit; ///< Expanded payloads, including nested containers.
            std::size_t Records = 100000;              ///< Files and explicit or implied directories.
            std::size_t Names = 32u << 20;             ///< UTF-8 bytes held as path keys.
            std::size_t Index = 96u << 20;             ///< Central directories and their lookup tables.
        };

        /// Mounts one file, charging its directory to the shared budget.
        /// @param source ZIP file to index.
        /// @param budget Remaining resources for this entire import or discovery.
        /// @param verify Check member data before returning.
        /// @return Read-only view of the mounted root.
        static Path Mount(const Path& source, Budget& budget, bool verify);

        /// Reads the index once. Throws for unreadable archives or ambiguous paths.
        /// @param file Loose or nested ZIP file.
        /// @param budget Remaining space for the package index and expanded contents.
        Archive(Path file, Budget& budget);
        /// Releases the central directory before closing its backing stream.
        ~Archive();
        Archive(const Archive&) = delete;
        Archive& operator=(const Archive&) = delete;

        /// @return Source whose first byte corresponds to offset zero.
        const Path& GetFile() const noexcept;
        /// @param path Normalized name within the archive.
        /// @return Immutable member information or null.
        const Entry* Find(const std::filesystem::path& path) const;
        /// @param folder Member directory to enumerate.
        /// @return Immediate children as paths from the root.
        std::vector<std::filesystem::path> GetChildren(const std::filesystem::path& folder) const;
        /// @param entry Stored file with a local header.
        /// @return Offset of its first byte, throwing on invalid ranges.
        std::uint64_t GetOffset(const Entry& entry);
        /// @param offset First byte to read from the container.
        /// @param destination Storage for count bytes.
        /// @param count Number of bytes requested.
        /// @return Number read, possibly short at EOF.
        std::size_t Read(std::uint64_t offset, void* destination, std::size_t count);
        /// @return Decoder view with per-reader error state, borrowing this immutable index.
        mz_zip_archive GetReader() const noexcept;

    private:
        /// Validates the local headers, payload sizes and CRCs before import.
        void Validate() const;
        /// Builds a portable index including implied directories.
        /// @param budget Remaining space for entries in this operation.
        void Index(Budget& budget);

        Path file;                                      ///< Backing package path.
        Input stream;                                   ///< Kept open across installation changes.
        std::mutex mutex;                               ///< Serializes seeks on the shared file only.
        mz_zip_archive zip = {};                        ///< Owner of the central directory.
        std::map<std::filesystem::path, Entry> entries; ///< Index keyed by normalized member names.
    };
}
