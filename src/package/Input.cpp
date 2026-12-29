#include <runner/package/Input.hpp>

#include <runner/package/Archive.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <utility>

namespace runner::package
{
    namespace
    {
        /// A bounded read window. Large sequential reads go straight to caller storage.
        class Member final : public std::streambuf
        {
        public:
            /// @param owner Directory and backing file shared by concurrent member streams.
            /// @param item Indexed member whose bytes this cursor reads.
            Member(std::shared_ptr<Archive> owner, const Archive::Entry& item) :
                archive(std::move(owner)),
                entry(item),
                reader(archive->GetReader()),
                offset(item.Deflated ? 0 : archive->GetOffset(item))
            {
                setg(window.data(), window.data(), window.data());
            }

        private:
            /// Releases a partially read DEFLATE stream on close or rewind.
            struct Release
            {
                /// @param decoder Decoder state to discard.
                void operator()(mz_zip_reader_extract_iter_state* decoder) const noexcept
                {
                    mz_zip_reader_extract_iter_free(decoder);
                }
            };

            /// @return Position visible to the caller, accounting for unread data.
            std::uint64_t Position() const
            {
                return end - static_cast<std::uint64_t>(egptr() - gptr());
            }

            /// @param position Absolute uncompressed offset.
            /// @param out Destination buffer.
            /// @param size Requested byte count, limited to the member boundary.
            /// @return Bytes read, throwing if the archive changed while open.
            std::size_t Fetch(std::uint64_t position, char* out, std::size_t size)
            {
                const auto count = std::min<std::uint64_t>(size, entry.Size - position);
                if (!count)
                    return 0;
                if (!entry.Deflated)
                {
                    if (archive->Read(offset + position, out, count) != count)
                        throw std::runtime_error("Short archive read");
                    if (position == checked)
                    {
                        crc = static_cast<std::uint32_t>(mz_crc32(crc, reinterpret_cast<const unsigned char*>(out), count));
                        checked += count;
                        if (checked == entry.Size && crc != entry.CRC)
                            throw std::runtime_error("Damaged stored member");
                    }
                    return count;
                }
                if (!cursor || position < decoded)
                {
                    cursor.reset(mz_zip_reader_extract_iter_new(&reader, entry.Index, 0));
                    if (!cursor)
                        throw std::runtime_error("Cannot open compressed member");
                    decoded = 0;
                }
                while (decoded < position)
                {
                    const auto skip = std::min<std::uint64_t>(window.size(), position - decoded);
                    if (mz_zip_reader_extract_iter_read(cursor.get(), window.data(), skip) != skip)
                        throw std::runtime_error("Cannot seek in compressed member");
                    decoded += skip;
                }
                if (mz_zip_reader_extract_iter_read(cursor.get(), out, count) != count)
                    throw std::runtime_error("Short compressed member");
                decoded += count;
                if (decoded == entry.Size && !mz_zip_reader_extract_iter_free(cursor.release()))
                    throw std::runtime_error("Damaged compressed member");
                return count;
            }

            /// @return First available byte or end of file after refilling.
            int_type underflow() override
            {
                if (gptr() == egptr())
                {
                    const auto count = Fetch(end, window.data(), window.size());
                    if (!count)
                        return traits_type::eof();
                    setg(window.data(), window.data(), window.data() + count);
                    end += count;
                }
                return traits_type::to_int_type(*gptr());
            }

            /// @param out Buffer to fill.
            /// @param requested Number of bytes requested.
            /// @return Bytes copied, stopping at EOF.
            std::streamsize xsgetn(char* out, std::streamsize requested) override
            {
                if (requested <= 0)
                    return 0;
                const auto buffered = std::min<std::streamsize>(requested, egptr() - gptr());
                if (buffered)
                {
                    std::memcpy(out, gptr(), buffered);
                    gbump(static_cast<int>(buffered));
                }
                const auto remaining = requested - buffered;
                if (remaining < static_cast<std::streamsize>(window.size()))
                    return buffered + std::streambuf::xsgetn(out + buffered, remaining);
                const auto count = Fetch(end, out + buffered, static_cast<std::size_t>(remaining));
                end += count;
                setg(window.data(), window.data(), window.data());
                return buffered + static_cast<std::streamsize>(count);
            }

            /// @param distance Signed movement from the selected origin.
            /// @param origin Beginning, end or current position.
            /// @param mode Stream access mode.
            /// @return New position or -1 for a seek outside the file.
            pos_type seekoff(off_type distance, std::ios_base::seekdir origin, std::ios_base::openmode mode) override
            {
                if (!(mode & std::ios_base::in))
                    return pos_type(-1);
                off_type start = 0;
                if (origin == std::ios_base::cur)
                    start = static_cast<off_type>(Position());
                else if (origin == std::ios_base::end)
                    start = static_cast<off_type>(entry.Size);
                if (distance < -start || distance > static_cast<off_type>(entry.Size) - start)
                    return pos_type(-1);
                const auto next = static_cast<std::uint64_t>(start + distance);
                if (next <= end && end - next <= static_cast<std::uint64_t>(egptr() - eback()))
                {
                    setg(eback(), egptr() - (end - next), egptr());
                }
                else
                {
                    end = next;
                    setg(window.data(), window.data(), window.data());
                }
                return pos_type(start + distance);
            }

            /// @param position Absolute member offset.
            /// @param mode Stream access mode.
            /// @return New position or -1 for an invalid seek.
            pos_type seekpos(pos_type position, std::ios_base::openmode mode) override
            {
                return seekoff(static_cast<off_type>(position), std::ios_base::beg, mode);
            }

            std::shared_ptr<Archive> archive;                                  ///< Retains the containing member chain.
            const Archive::Entry& entry;                                       ///< Immutable record in the archive.
            mz_zip_archive reader;                                             ///< Decoder state with a borrowed index.
            const std::uint64_t offset;                                        ///< First stored byte in the immediate archive.
            std::unique_ptr<mz_zip_reader_extract_iter_state, Release> cursor; ///< Lazy DEFLATE state.
            std::uint64_t checked = 0;                                         ///< Sequential prefix consumed for stored-file validation.
            std::uint32_t crc = MZ_CRC32_INIT;                                 ///< Checksum of that prefix.
            std::uint64_t decoded = 0;                                         ///< Position of the inflater, independent of seeks.
            std::uint64_t end = 0;                                             ///< Member offset just after the buffered bytes.
            std::array<char, 8192> window;                                     ///< Bounded small-read buffer and seek scratch.
        };
    }

    Input::Input(const Path& file, std::ios_base::openmode mode) :
        std::istream(nullptr)
    {
        if (file.archive)
        {
            if (const auto* entry = file.archive->Find(file.path); entry && !entry->Directory)
            {
                try
                {
                    buffer = std::make_unique<Member>(file.archive, *entry);
                }
                catch (const std::runtime_error&)
                {
                    // A bad local header fails open just like an unreadable loose file.
                }
            }
        }
        else
        {
            auto native = std::make_unique<std::filebuf>();
            if (native->open(file.path, std::ios_base::in | std::ios_base::binary))
                buffer = std::move(native);
        }
        if (buffer)
        {
            rdbuf(buffer.get());
            if (mode & std::ios_base::ate)
                seekg(0, std::ios_base::end);
        }
        else
        {
            setstate(std::ios_base::failbit);
        }
    }

    Input::~Input() = default;
}
