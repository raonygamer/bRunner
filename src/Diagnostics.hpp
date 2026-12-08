#pragma once

#include <bjit/Log.hpp>
#include <bkrnl/Log.hpp>

#include <string>
#include <string_view>

namespace runner
{
    // The lines bRunner shows of bJIT's and bKRNL's work on standard error, each tagged with
    // where it comes from, in color on a terminal that shows it. LogControl writes them.
    //
    // The title's debug output and the kernel's diagnostics always show. --log adds
    // more, as a comma-separated list of: jit (blocks translated), magnum (what Magnum did to
    // them), drops (translations dropped), links (exits linked, which are many), coherence
    // (where blocks differ from their reference; see --enforce-coherence), threads,
    // memory, files and sections (what the title asks the kernel for), and bjit, bkrnl and
    // all for each library's or everything.
    class Diagnostics
    {
    public:
        // Reads a comma-separated list of categories, and tells of names it does not know.
        static Diagnostics fromCategories(std::string_view categories);

        bjit::LogCategories jitCategories() const noexcept
        {
            return m_JIT;
        }

        bkrnl::LogCategories kernelCategories() const noexcept
        {
            return m_Kernel;
        }

        // The line as standard error shows it: tagged, and in color where that shows.
        std::string decorate(bjit::LogCategory category, std::string_view line) const;
        std::string decorate(bkrnl::LogCategory category, std::string_view line) const;

    private:
        bjit::LogCategories m_JIT = 0;
        bkrnl::LogCategories m_Kernel = bkrnl::LogCategory::Debug | bkrnl::LogCategory::Diagnostics;
        bool m_Color = false;
    };
}
