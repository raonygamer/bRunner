#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace runner
{
    // Where a line of the log comes from.
    enum class LogSource : std::uint8_t
    {
        // bRunner's own.
        Runner,
        // bJIT's: Category is a bjit::LogCategory.
        JIT,
        // bKRNL's, the title's debug output included: Category is a KernelLog.
        Kernel,
        // The runtime's and the mods', through Context::Log.
        Module
    };

    // bKRNL's categories, which bRunner keeps to itself, as LogFeed hands them on: the same
    // bits as bkrnl::LogCategory's.
    enum class KernelLog : std::uint32_t
    {
        // The title's debug output, DbgPrint's.
        Debug = 1u << 0,
        // The kernel's own warnings, the title's unhandled exceptions and its shutdowns.
        Diagnostics = 1u << 1,
        Threads = 1u << 2,
        Memory = 1u << 3,
        Files = 1u << 4,
        Sections = 1u << 5,
    };

    inline constexpr std::uint32_t AllKernelLogs = 0x3F;

    struct LogEntry
    {
        // Counts every line from bRunner's start, from 1.
        std::uint64_t Sequence = 0;
        LogSource Source = LogSource::Runner;
        std::uint32_t Category = 0;
        // Since bRunner started.
        double Seconds = 0.0;
        // Without its tag or a line end.
        std::string Text;
    };

    // The recent lines of bRunner's log, bJIT's and bKRNL's, and the modules', for an overlay
    // to show: the most recent thousand or so, older lines dropped. bRunner's own and the
    // modules' lines, the title's debug output and the kernel's diagnostics always come in;
    // bJIT's and bKRNL's other categories only while asked for, or while --log shows them,
    // as they cost the libraries their work. bRunner's own; thread-safe.
    class LogFeed
    {
    public:
        // Sets lines to the lines after sequence after, oldest first, as far as the feed
        // still holds them, reusing their strings, and returns the last line's sequence, or
        // after where none came.
        virtual std::uint64_t Read(std::uint64_t after, std::vector<LogEntry>& lines) const = 0;
        // The last line's sequence, 0 before the first: where a reader that wants only the
        // lines to come starts.
        virtual std::uint64_t GetLast() const = 0;

        // Asks for bJIT's and bKRNL's categories given, as bjit::LogCategories and KernelLog
        // masks, until released; returns the request. Only the categories built in come: see
        // GetBuiltJITCategories and GetBuiltKernelCategories.
        virtual std::uint32_t Request(std::uint32_t jit, std::uint32_t kernel) = 0;
        virtual void Release(std::uint32_t request) = 0;

        // The categories this build of each library has: bJIT's none, and bKRNL's the
        // title's debug output and its diagnostics only, but in debug builds.
        virtual std::uint32_t GetBuiltJITCategories() const noexcept = 0;
        virtual std::uint32_t GetBuiltKernelCategories() const noexcept = 0;

    protected:
        ~LogFeed() = default;
    };
}
