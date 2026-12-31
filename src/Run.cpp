#include <runner/Diagnostics.hpp>
#include <runner/LogControl.hpp>
#include <runner/platform/LibraryLifetime.hpp>

#include <runner/CommandLine.hpp>
#include <runner/Log.hpp>
#include <runner/Run.hpp>
#include <runner/game/GameDisc.hpp>
#include <runner/platform/Paths.hpp>
#include <runner/platform/Restart.hpp>
#include <runner/platform/ThreadName.hpp>
#include <runner/runtime/Runtime.hpp>

#include <bjit/Magnum.hpp>
#include <bjit/guest/Machine.hpp>
#include <bkrnl/Kernel.hpp>

#include <cstdlib>
#include <exception>
#include <expected>
#include <format>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace
{
    /// Publishes a message on the module channel of the process log.
    ///
    /// @param text Completed line, without a trailing newline.
    void LogModule(std::string_view text)
    {
        runner::WriteLine(text);
        runner::PublishLine(runner::LogSource::Module, 0, text);
    }

    /// Loads the selected executable and binds its kernel before entering the runtime.
    ///
    /// @param runtime Owner of title execution and platform resources.
    /// @param launch Options finalized by the runtime.
    /// @return Runtime exit code or failure if the title cannot be loaded.
    std::expected<int, std::string> LoadTitle(runner::runtime::Runtime& runtime, const runner::Launch& launch)
    {
        const auto& options = launch.Options;
        auto disc = runner::game::GameDisc::Open(options.Game);
        if (!disc)
        {
            return std::unexpected(disc.error().Message);
        }
        if (options.TitleAddressing != "automatic")
        {
            const auto mode = options.TitleAddressing == "based" ? bjit::guest::Addressing::Based : bjit::guest::Addressing::Identity;
            if (auto set = bjit::guest::SetAddressing(mode); !set)
            {
                return std::unexpected(set.error().Message);
            }
        }
        if (options.Magnum == "off")
        {
            bjit::magnum::SetMode(bjit::magnum::Mode::Off);
            runner::LogLine("magnum: off");
        }
        else if (options.Magnum == "translation")
        {
            bjit::magnum::SetMode(bjit::magnum::Mode::AtTranslation);
            runner::LogLine("magnum: inline");
        }
        const runner::Diagnostics diagnostics = runner::Diagnostics::FromCategories(options.Log);
        // Before the libraries, whose logs it receives, and after which it goes.
        runner::LogControl logs(diagnostics);
        bjit::guest::Machine machine;
        if (options.Debugger)
        {
            if (auto enabled = machine.EnableDebugger(); !enabled)
            {
                return std::unexpected(enabled.error().Message);
            }
            runner::LogLine("debugger: guest instruction probes enabled");
        }
        logs.Attach(&machine);
        if (auto loaded = disc->LoadExecutable(machine); !loaded)
        {
            return std::unexpected(loaded.error().Message);
        }
        if (bjit::guest::GetAddressing() == bjit::guest::Addressing::Based)
        {
            runner::LogLine("memory: title based at {:#x}", bjit::guest::GetBase());
        }
        else
        {
            runner::LogLine("memory: title at native addresses");
        }
        if (options.PerfMap && !runner::platform::GetPerfMapPath().empty())
        {
            if (auto described = machine.SetCodeMap(runner::platform::GetPerfMapPath()); !described)
            {
                runner::LogLine("bRunner: {}", described.error().Message);
            }
        }
        if (!options.TranslationDump.empty())
        {
            if (auto dumping = machine.SetTranslationDump(options.TranslationDump); !dumping)
            {
                runner::LogLine("bRunner: {}", dumping.error().Message);
            }
        }
        bkrnl::KernelOptions kernelOptions;
        kernelOptions.Widescreen = options.Widescreen;
        kernelOptions.DiscRoot = disc->GetFolder();
        kernelOptions.Disc = disc->GetImage();
        kernelOptions.DiscFiles = disc->GetProvided();
        kernelOptions.StorageRoot = options.HardDisk;
        kernelOptions.Log = logs.KernelSink();
        kernelOptions.LogCategories = logs.GetKernelCategories();
        auto kernel = bkrnl::Kernel::Attach(machine, std::move(kernelOptions));
        if (!kernel)
        {
            return std::unexpected(kernel.error().Message);
        }
        logs.Attach(&*kernel);
        runner::Context context{
            .Startup = launch,
            .Machine = &machine,
            .Kernel = &*kernel,
            .Disc = &*disc,
            .Log = LogModule,
            .Logs = &logs,
        };
        return runtime.Run(context);
    }

    /// Parses arguments and owns the subsystems for one run.
    ///
    /// @param argc Argument count including the program name.
    /// @param argv Original process arguments, also passed to a requested restart.
    /// @return Success for normal exit or a diagnostic request, failure for invalid options or startup errors.
    std::expected<int, std::string> RunGame(int argc, char** argv)
    {
        auto line = runner::CommandLine::Parse(std::span<const char* const>(argv + 1, argv + argc));
        if (!line)
        {
            return std::unexpected(std::format("{}\n\n{}", line.error(), runner::CommandLine::GetUsage()));
        }
        if (line->ShowVersion)
        {
            std::println("bRunner {} (bJIT {}, bKRNL {})", RUNNER_VERSION, bjit::GetVersion(), bkrnl::GetVersion());
            return EXIT_SUCCESS;
        }
        auto runtime = runner::runtime::Runtime::Open(line->Mods);
        if (line->ShowHelp)
        {
            std::print("{}", runner::CommandLine::GetUsage());
            if (runtime)
            {
                std::print("{}", runtime->GetUsage());
            }
            return EXIT_SUCCESS;
        }
        if (!runtime)
        {
            return std::unexpected(runtime.error());
        }
        runner::Launch launch{
            .RunnerVersion = RUNNER_VERSION,
            .JITVersion = bjit::GetVersion(),
            .KernelVersion = bkrnl::GetVersion(),
            .System = runner::platform::SharedLibrary::GetSystemName(),
            .Architecture = RUNNER_ARCHITECTURE,
            .Executable = runner::platform::GetExecutablePath(),
            .Package = runtime->GetPackage(),
            .Arguments = std::span<const char* const>(argv, argv + argc),
            .RuntimeArguments = line->RuntimeArguments,
            .Options = std::move(static_cast<runner::RunnerOptions&>(*line)),
            .GameGiven = line->GameGiven,
#ifndef NDEBUG
            .DebugBuild = true,
#endif
        };
        const auto prepared = runtime->Prepare(launch);
        if (!prepared)
        {
            return std::unexpected(prepared.error());
        }
        if (!*prepared)
        {
            return EXIT_SUCCESS;
        }
        if (launch.Options.Debugger)
        {
            launch.Options.Magnum = "off";
        }
        return LoadTitle(*runtime, launch);
    }
}

int runner::Run(int argc, char** argv, StartupError report)
{
    runner::platform::IdentifyThisThread("Main Thread");
    std::expected<int, std::string> result;
    try
    {
        result = RunGame(argc, argv);
    }
    catch (const std::exception& error)
    {
        result = std::unexpected(error.what());
    }
    runner::platform::ReleasePackages();
    if (!result)
    {
        runner::LogLine("bRunner: {}", result.error());
        if (report)
        {
            report(result.error().c_str());
        }
        return EXIT_FAILURE;
    }
    if (*result == EXIT_SUCCESS && runner::platform::IsRestartRequested())
    {
        runner::LogLine("bRunner: restarting");
        return runner::platform::Restart(argc, argv);
    }
    return *result;
}
