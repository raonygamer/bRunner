#pragma once

#include <runner/package/Path.hpp>

#include <istream>
#include <memory>

namespace runner::package
{
    /// Independent seekable input stream. Stored files read their byte range directly.
    /// Deflated entries inflate incrementally and restart only for an uncached backward seek.
    class RUNNER_API Input final : public std::istream
    {
    public:
        /// @param file Member to read. Missing files open with failbit set.
        /// @param mode Optional binary or end positioning flags.
        explicit Input(const Path& file, std::ios_base::openmode mode = std::ios_base::binary);
        /// Releases the stream buffer and the archive references it holds.
        ~Input() override;

    private:
        std::unique_ptr<std::streambuf> buffer; ///< File or ZIP entry backing this stream.
    };
}
