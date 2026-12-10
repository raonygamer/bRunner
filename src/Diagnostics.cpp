#include "Diagnostics.hpp"

#include "Log.hpp"
#include "platform/Terminal.hpp"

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
        // ANSI styles.
        constexpr std::string_view Reset = "\x1b[0m";
        constexpr std::string_view Bold = "\x1b[1m";

        struct Name
        {
            std::string_view Text;
            bjit::LogCategories JIT;
            bkrnl::LogCategories Kernel;
        };

        constexpr std::array Names = {
            Name{ "jit", static_cast<bjit::LogCategories>(bjit::LogCategory::Translation), 0 },
            Name{ "magnum", static_cast<bjit::LogCategories>(bjit::LogCategory::Optimization), 0 },
            Name{ "drops", static_cast<bjit::LogCategories>(bjit::LogCategory::Invalidation), 0 },
            Name{ "links", static_cast<bjit::LogCategories>(bjit::LogCategory::Linking), 0 },
            Name{ "coherence", static_cast<bjit::LogCategories>(bjit::LogCategory::Coherence), 0 },
            Name{ "lowering", static_cast<bjit::LogCategories>(bjit::LogCategory::Lowering), 0 },
            Name{ "comparison", static_cast<bjit::LogCategories>(bjit::LogCategory::Comparison), 0 },
            Name{ "throughput", static_cast<bjit::LogCategories>(bjit::LogCategory::Throughput), 0 },
            Name{ "threads", 0, static_cast<bkrnl::LogCategories>(bkrnl::LogCategory::Threads) },
            Name{ "memory", 0, static_cast<bkrnl::LogCategories>(bkrnl::LogCategory::Memory) },
            Name{ "files", 0, static_cast<bkrnl::LogCategories>(bkrnl::LogCategory::Files) },
            Name{ "sections", 0, static_cast<bkrnl::LogCategories>(bkrnl::LogCategory::Sections) },
            Name{ "bjit", bjit::AllLogCategories, 0 },
            Name{ "bkrnl", 0, bkrnl::AllLogCategories },
            Name{ "all", bjit::AllLogCategories, bkrnl::AllLogCategories },
        };

        // A line's tag and the color it shows in.
        struct Tag
        {
            std::string_view Text;
            std::string_view Color;
        };

        Tag tagOf(bjit::LogCategory category, std::string_view line)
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
            case bjit::LogCategory::Coherence:
                return { "bJIT coherence", "\x1b[1;31m" };
            case bjit::LogCategory::Lowering:
                return { "bJIT lowering", "\x1b[2;36m" };
            case bjit::LogCategory::Comparison:
                // A notice is most often only tighter code.
                return { "bJIT compare", line.starts_with("notice: ") ? "\x1b[32m" : "\x1b[33m" };
            case bjit::LogCategory::Throughput:
                return { "bJIT throughput", "\x1b[96m" };
            }
            return { "bJIT", "" };
        }

        Tag tagOf(bkrnl::LogCategory category)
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

        // The line with its tag, and with addresses in bold where color shows.
        std::string tagged(Tag tag, std::string_view line, bool color)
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

    Diagnostics Diagnostics::fromCategories(std::string_view categories)
    {
        Diagnostics diagnostics;
        diagnostics.m_Color = platform::supportsColor(stderr);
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
                setLogTimings(true);
#else
                logLine("--log: timings: debug builds only");
#endif
                continue;
            }
            bool known = false;
            for (const Name& name : Names)
            {
                if (name.Text == word)
                {
                    diagnostics.m_JIT |= name.JIT;
                    diagnostics.m_Kernel |= name.Kernel;
                    known = true;
                }
            }
            if (!known)
            {
                logLine("--log: unknown category {}; categories: jit, magnum, drops, links, coherence, lowering, comparison, throughput, threads, memory, files, sections, bjit, bkrnl, all, timings", word);
            }
        }
        // Release builds leave the libraries' frequent categories out, as they cost a check
        // on paths taken often.
        if ((diagnostics.m_JIT & ~bjit::builtLogCategories()) != 0)
        {
            logLine("--log: bJIT built without jit, magnum, links and lowering logging (-DBJIT_LOGGING=ON)");
        }
        if ((diagnostics.m_Kernel & ~bkrnl::builtLogCategories()) != 0)
        {
            logLine("--log: bKRNL built without threads, memory, files and sections logging (-DBKRNL_LOGGING=ON)");
        }
        return diagnostics;
    }

    std::string Diagnostics::decorate(bjit::LogCategory category, std::string_view line) const
    {
        return tagged(tagOf(category, line), line, m_Color);
    }

    std::string Diagnostics::decorate(bkrnl::LogCategory category, std::string_view line) const
    {
        return tagged(tagOf(category), line, m_Color);
    }
}
