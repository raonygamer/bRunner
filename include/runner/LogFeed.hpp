#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace runner
{
    /// Where a line of the log comes from.
    enum class LogSource : std::uint8_t
    {
        /// BRunner's own.
        Runner,
        /// BJIT's: Category is a bjit::LogCategory.
        JIT,
        /// BKRNL's, the title's debug output included: Category is a KernelLog.
        Kernel,
        /// The runtime's and the mods', through Context::Log.
        Module
    };

    /// BKRNL's categories, which bRunner keeps to itself, as LogFeed hands them on: the same bits as
    /// bkrnl::LogCategory's.
    enum class KernelLog : std::uint32_t
    {
        /// The title's debug output, DbgPrint's.
        Debug = 1u << 0,
        /// The kernel's own warnings, the title's unhandled exceptions and its shutdowns.
        Diagnostics = 1u << 1,
        Threads = 1u << 2,  ///< Title thread lifetime and scheduling.
        Memory = 1u << 3,   ///< Kernel allocations and mappings.
        Files = 1u << 4,    ///< Requests to the console file system.
        Sections = 1u << 5, ///< Loading and unloading executable sections.
    };

    inline constexpr std::uint32_t AllKernelLogs = 0x3F; ///< Mask requesting every category exposed by KernelLog.

    /// One owned line from the bounded diagnostic history.
    struct LogEntry
    {
        /// Counts every line from bRunner's start, from 1.
        std::uint64_t Sequence = 0;
        LogSource Source = LogSource::Runner; ///< Identifies which library's category mask applies.
        std::uint32_t Category = 0;           ///< Source-specific category bit or zero for unclassified output.
        /// Since bRunner started.
        double Seconds = 0.0;
        /// Without its tag or a line end.
        std::string Text;
    };

    /// The recent lines of bRunner's log, bJIT's and bKRNL's, and the modules', for an overlay to show: the most
    /// recent thousand or so, older lines dropped. bRunner's own and the modules' lines, the title's debug output
    /// and the kernel's diagnostics always come in; bJIT's and bKRNL's other categories only while asked for, or
    /// while --log shows them, as they cost the libraries their work. bRunner's own; thread-safe.
    class LogFeed
    {
    public:
        /// Copies retained entries after a cursor in ascending order, reusing the destination strings.
        ///
        /// @param after Last sequence seen, or zero for all retained lines.
        /// @param lines Receives the available suffix of the feed.
        /// @return Sequence of the last entry copied or @p after if none remain.
        virtual std::uint64_t Read(std::uint64_t after, std::vector<LogEntry>& lines) const = 0;
        /// Finds a starting cursor for following new output.
        ///
        /// @return The newest sequence or zero before any output.
        virtual std::uint64_t GetLast() const = 0;

        /// Adds a subscription to the categories enabled at build time.
        ///
        /// @param jit Mask of bJIT categories.
        /// @param kernel Mask of KernelLog bits.
        /// @return A handle for Release.
        virtual std::uint32_t Request(std::uint32_t jit, std::uint32_t kernel) = 0;
        /// Removes one subscription without disturbing other readers.
        ///
        /// @param request Handle previously returned by Request.
        virtual void Release(std::uint32_t request) = 0;

        /// Checks which translation diagnostics this build can emit.
        ///
        /// @return Mask of bJIT categories compiled in.
        virtual std::uint32_t GetBuiltJITCategories() const noexcept = 0;
        /// Checks which kernel diagnostics this build can emit.
        ///
        /// @return Mask of KernelLog categories compiled in.
        virtual std::uint32_t GetBuiltKernelCategories() const noexcept = 0;

    protected:
        /// Leaves the log and its subscriptions under the host's ownership.
        ~LogFeed() = default;
    };
}
