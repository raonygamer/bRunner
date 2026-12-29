#include <runner/Diagnostics.hpp>

#include <runner/Log.hpp>
#include <runner/platform/Terminal.hpp>

#include <array>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <string>
#include <string_view>

namespace runner
{
    namespace
    {
        /// Restores the terminal attributes after a coloured tag.
        constexpr std::string_view Reset = "\x1b[0m";
        constexpr std::string_view Bold = "\x1b[1m"; ///< Emphasizes the subsystem label.

        /// Associates a command-line category with both libraries' masks.
        struct Name
        {
            std::string_view Text;       ///< Token accepted in the comma-separated list.
            bjit::LogCategories JIT;     ///< Translation diagnostics enabled by this token.
            bkrnl::LogCategories Kernel; ///< Kernel diagnostics enabled by this token.
        };

        /// Single-category switches and their aggregate names.
        constexpr std::array Names = {
            Name{ "jit", static_cast<bjit::LogCategories>(bjit::LogCategory::Translation), 0 },
            Name{ "magnum", static_cast<bjit::LogCategories>(bjit::LogCategory::Optimization), 0 },
            Name{ "drops", static_cast<bjit::LogCategories>(bjit::LogCategory::Invalidation), 0 },
            Name{ "links", static_cast<bjit::LogCategories>(bjit::LogCategory::Linking), 0 },
            Name{ "hooks", static_cast<bjit::LogCategories>(bjit::LogCategory::Hooks), 0 },
            Name{ "threads", 0, static_cast<bkrnl::LogCategories>(bkrnl::LogCategory::Threads) },
            Name{ "memory", 0, static_cast<bkrnl::LogCategories>(bkrnl::LogCategory::Memory) },
            Name{ "files", 0, static_cast<bkrnl::LogCategories>(bkrnl::LogCategory::Files) },
            Name{ "sections", 0, static_cast<bkrnl::LogCategories>(bkrnl::LogCategory::Sections) },
            Name{ "bjit", bjit::AllLogCategories, 0 },
            Name{ "bkrnl", 0, bkrnl::AllLogCategories },
            Name{ "all", bjit::AllLogCategories, bkrnl::AllLogCategories },
        };

        /// A line's tag and the color it shows in.
        struct Tag
        {
            std::string_view Text;  ///< Subsystem label shown before each line.
            std::string_view Color; ///< Terminal escape sequence or empty for no colour.
        };

        /// Selects the prefix for a library message.
        ///
        /// @param category Diagnostic channel that emitted the message.
        /// @return Label and optional colour with a library-wide fallback.
        Tag TagOf(bjit::LogCategory category)
        {
            switch (category)
            {
            case bjit::LogCategory::Translation:
                return { "bJIT", "\x1b[36m" };
            case bjit::LogCategory::Optimization:
                return { "bJIT magnum", "\x1b[1;35m" };
            case bjit::LogCategory::Invalidation:
                return { "bJIT drop", "\x1b[33m" };
            case bjit::LogCategory::Linking:
                return { "bJIT link", "\x1b[2;34m" };
            case bjit::LogCategory::Hooks:
                return { "bJIT hook", "\x1b[93m" };
            }
            return { "bJIT", "" };
        }

        /// Selects the prefix for a library message.
        ///
        /// @param category Diagnostic channel that emitted the message.
        /// @return Label and optional colour with a library-wide fallback.
        Tag TagOf(bkrnl::LogCategory category)
        {
            switch (category)
            {
            case bkrnl::LogCategory::Debug:
                return { "title", "\x1b[32m" };
            case bkrnl::LogCategory::Diagnostics:
                return { "bKRNL", "\x1b[1;31m" };
            case bkrnl::LogCategory::Threads:
                return { "bKRNL thread", "\x1b[94m" };
            case bkrnl::LogCategory::Memory:
                return { "bKRNL memory", "\x1b[96m" };
            case bkrnl::LogCategory::Files:
                return { "bKRNL file", "\x1b[93m" };
            case bkrnl::LogCategory::Sections:
                return { "bKRNL section", "\x1b[95m" };
            }
            return { "bKRNL", "" };
        }

        /// Formats one diagnostic line.
        ///
        /// @param tag Subsystem name and colour.
        /// @param line Original message.
        /// @param color Whether to emit terminal escape sequences.
        /// @return A message ready for terminal output.
        std::string Tagged(Tag tag, std::string_view line, bool color)
        {
            if (!color)
            {
                return std::format("[{}] {}", tag.Text, line);
            }
            std::string text = std::format("{}[{}]{} ", tag.Color, tag.Text, Reset);
            text.reserve(text.size() + line.size() + 32);
            for (std::size_t i = 0; i < line.size();)
            {
                if (line[i] == '0' && i + 2 < line.size() && line[i + 1] == 'x' && std::isxdigit(static_cast<unsigned char>(line[i + 2])))
                {
                    std::size_t end = i + 2;
                    while (end < line.size() && std::isxdigit(static_cast<unsigned char>(line[end])))
                    {
                        end++;
                    }
                    text += Bold;
                    text += line.substr(i, end - i);
                    text += Reset;
                    i = end;
                }
                else
                {
                    text += line[i++];
                }
            }
            return text;
        }
    }

    Diagnostics Diagnostics::FromCategories(std::string_view categories)
    {
        Diagnostics diagnostics;
        diagnostics.color = platform::SupportsColor(stderr);
        std::string_view rest = categories;
        while (!rest.empty())
        {
            const std::size_t comma = rest.find(',');
            const std::string_view word = rest.substr(0, comma);
            rest = comma == std::string_view::npos ? std::string_view() : rest.substr(comma + 1);
            if (word.empty())
            {
                continue;
            }
            if (word == "timings")
            {
#ifndef NDEBUG
                SetLogTimings(true);
#else
                LogLine("--log: timings: debug builds only");
#endif
                continue;
            }
            bool known = false;
            for (const Name& name : Names)
            {
                if (name.Text == word)
                {
                    diagnostics.jit |= name.JIT;
                    diagnostics.kernel |= name.Kernel;
                    known = true;
                }
            }
            if (!known)
            {
                LogLine("--log: unknown category {}; categories: jit, magnum, drops, links, threads, memory, files, sections, bjit, bkrnl, all, timings", word);
            }
        }
        // Release builds leave the libraries' logs out, as they cost a check on hot paths.
        if (diagnostics.jit != 0 && !bjit::LogBuilt())
        {
            LogLine("--log: bJIT built without logging (-DBJIT_LOGGING=ON)");
        }
        if ((diagnostics.kernel & ~bkrnl::GetBuiltLogCategories()) != 0)
        {
            LogLine("--log: bKRNL built without threads, memory, files and sections logging (-DBKRNL_LOGGING=ON)");
        }
        return diagnostics;
    }

    std::string Diagnostics::Decorate(bjit::LogCategory category, std::string_view line) const
    {
        return Tagged(TagOf(category), line, color);
    }

    std::string Diagnostics::Decorate(bkrnl::LogCategory category, std::string_view line) const
    {
        return Tagged(TagOf(category), line, color);
    }
}
