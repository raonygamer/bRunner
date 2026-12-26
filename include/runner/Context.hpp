#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

namespace bjit::guest
{
    class Machine;
}

namespace bkrnl
{
    class Kernel;
}

namespace runner::runtime
{
    struct RuntimePackage;
}

namespace runner
{
    class Disc;
    class LogFeed;

    /// Filesystem and translation options common to every runtime.
    struct RunnerOptions
    {
        std::filesystem::path Game;                ///< Disc image, extracted root or executable.
        std::filesystem::path HardDisk;            ///< Root directory for the guest hard disk.
        std::filesystem::path Mods;                ///< Folder searched for runtime packages.
        std::filesystem::path TranslationDump;     ///< Optional output directory for bJIT.
        std::string Log;                           ///< Comma-separated diagnostic categories.
        std::string Magnum = "translation";        ///< Optimization mode.
        std::string TitleAddressing = "automatic"; ///< Requested bJIT addressing mode.
        bool PerfMap = false;                      ///< Publish profiler mappings for generated code.
        bool Debugger = false;                     ///< Enable instruction probes before loading the executable.
        bool Widescreen = true;                    ///< Initial kernel display preference.
    };

    /// Process identity and paths available before the disc is opened.
    ///
    /// The runtime may select another image or change kernel options during preparation.
    /// Strings in both argument spans come from the original process arguments.
    struct Launch
    {
        std::string_view RunnerVersion;                     ///< Version of the bootstrap executable.
        std::string_view JITVersion;                        ///< Version reported by the shared translator.
        std::string_view KernelVersion;                     ///< Version reported by the shared kernel.
        std::string_view System;                            ///< Platform key used by package manifests.
        std::string_view Architecture;                      ///< Native processor architecture.
        std::filesystem::path Executable;                   ///< Path to this installation's executable, if available.
        const runtime::RuntimePackage& Package;             ///< Selected runtime and its installation directory.
        std::span<const char* const> Arguments;             ///< Original arguments including the program name.
        std::span<const std::string_view> RuntimeArguments; ///< Options left to the selected runtime.
        RunnerOptions Options;                              ///< Parsed bootstrap options.
        bool GameGiven = false;                             ///< The caller supplied an explicit game path.
        bool DebugBuild = false;                            ///< The runner includes debug diagnostics.
    };

    /// Services owned by bRunner for the duration of a runtime's Run call.
    ///
    /// The title is loaded and the kernel is attached. Only the selected runtime
    /// decides when to start the title and what platform services it needs.
    struct Context
    {
        /// Changes when the layout or contract of the launch or execution context changes.
        static constexpr std::uint32_t CurrentVersion = 36;

        std::uint32_t Version = CurrentVersion; ///< Runtime compatibility check.
        const Launch& Startup;                  ///< Launch information finalized by Prepare.
        bjit::guest::Machine* Machine;          ///< Loaded XBE and its recompiler.
        bkrnl::Kernel* Kernel;                  ///< Attached kernel, ready for the runtime to start.
        const runner::Disc* Disc;               ///< Image or extracted filesystem used for this launch.
        void (*Log)(std::string_view line);     ///< Writes one line to the console and log feed.
        runner::LogFeed* Logs;                  ///< Shared diagnostic feed.
    };
}
