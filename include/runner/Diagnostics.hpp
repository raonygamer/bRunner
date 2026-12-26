#pragma once

#include <runner/Export.hpp>

#include <bjit/Log.hpp>
#include <bkrnl/Log.hpp>

#include <string>
#include <string_view>

namespace runner
{
    /// The lines bRunner shows of bJIT's and bKRNL's work on standard error, each tagged with where it comes
    /// from, in color on a terminal that shows it. LogControl writes them.
    ///
    /// The title's debug output and the kernel's diagnostics always show. --log adds more, as a comma-separated
    /// list of: jit (blocks translated), magnum (what Magnum did to them), drops (translations dropped), links
    /// (exits linked, which are many), coherence (where blocks differ from their reference; see
    /// --enforce-coherence), threads, memory, files and sections (what the title asks the kernel for), and bjit,
    /// bkrnl and all for each library's or everything.
    class RUNNER_API Diagnostics
    {
    public:
        /// Reads a comma-separated list of categories, and tells of names it does not know.
        ///
        /// @param categories Comma-separated argument to `--log`.
        /// @return Requested terminal categories with mandatory kernel output included.
        static Diagnostics FromCategories(std::string_view categories);

        /// Reads the translation diagnostics requested for standard error.
        ///
        /// @return Requested bJIT category bits.
        bjit::LogCategories GetJITCategories() const noexcept
        {
            return jit;
        }

        /// Reads the kernel diagnostics requested for standard error.
        ///
        /// @return Requested kernel bits including debug output and diagnostics.
        bkrnl::LogCategories GetKernelCategories() const noexcept
        {
            return kernel;
        }

        /// Prepares a library message for standard error.
        ///
        /// @param category Source of the line within the library.
        /// @param line Unadorned message.
        /// @return Tagged text with terminal colours where available.
        std::string Decorate(bjit::LogCategory category, std::string_view line) const;
        /// Prepares a library message for standard error.
        ///
        /// @param category Source of the line within the library.
        /// @param line Unadorned message.
        /// @return Tagged text with terminal colours where available.
        std::string Decorate(bkrnl::LogCategory category, std::string_view line) const;

    private:
        bjit::LogCategories jit = 0; ///< Translation diagnostics selected at startup.
        /// Kernel diagnostics including the title's debug output.
        bkrnl::LogCategories kernel = bkrnl::LogCategory::Debug | bkrnl::LogCategory::Diagnostics;
        bool color = false; ///< Whether the terminal accepts colour escapes.
    };
}
