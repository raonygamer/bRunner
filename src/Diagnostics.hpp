#pragma once

#include <bjit/Log.hpp>
#include <bkrnl/Log.hpp>

namespace brunner
{
    // The lines bRunner shows of bJIT's and bKRNL's work, on standard error, each tagged
    // with where it comes from, in color on a terminal that shows it.
    //
    // The title's debug output and the kernel's diagnostics always show. BRUNNER_LOG adds
    // more, as a comma-separated list of: jit (blocks translated), magnum (what Magnum did to
    // them), drops (translations dropped), links (exits linked, which are many), threads,
    // memory, files and sections (what the title asks the kernel for), and bjit, bkrnl and
    // all for each library's or everything.
    class Diagnostics
    {
    public:
        // Reads BRUNNER_LOG, and tells of names it does not know.
        static Diagnostics fromEnvironment();

        bjit::LogCategories jitCategories() const noexcept
        {
            return m_JIT;
        }

        bkrnl::LogCategories kernelCategories() const noexcept
        {
            return m_Kernel;
        }

        bjit::LogSink jitSink() const;
        bkrnl::LogSink kernelSink() const;

    private:
        bjit::LogCategories m_JIT = 0;
        bkrnl::LogCategories m_Kernel = bkrnl::LogCategory::Debug | bkrnl::LogCategory::Diagnostics;
        bool m_Color = false;
    };
}
