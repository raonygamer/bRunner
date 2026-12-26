#include "CommandLine.hpp"
#include "Diagnostics.hpp"
#include "InputControl.hpp"
#include "LogControl.hpp"
#include "PresentationControl.hpp"
#include "Runner.hpp"
#include "SoundControl.hpp"
#include "platform/GamePicker.hpp"
#include "runtime/Runtime.hpp"
#include <runner/Log.hpp>
#include <runner/Run.hpp>
#include <runner/apu/Mixer.hpp>
#include <runner/d3d/Direct3D.hpp>
#include <runner/dsound/DirectSound.hpp>
#include <runner/game/GameDisc.hpp>
#include <runner/game/Revision.hpp>
#include <runner/nv2a/GPU.hpp>
#include <runner/nv2a/GPUThread.hpp>
#include <runner/platform/AudioOutput.hpp>
#include <runner/platform/Gamepads.hpp>
#include <runner/platform/Paths.hpp>
#include <runner/platform/Restart.hpp>
#include <runner/platform/ThreadName.hpp>
#include <runner/platform/Window.hpp>
#include <runner/render/RendererFactory.hpp>
#include <runner/xinput/XInput.hpp>

#include <bjit/Magnum.hpp>
#include <bjit/guest/Machine.hpp>
#include <bkrnl/Kernel.hpp>

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <format>
#include <optional>
#include <print>
#include <span>
#include <string_view>
#include <thread>

namespace
{
    /// Maps a guest stop to a diagnostic label.
    ///
    /// @param reason Reason reported by the machine.
    /// @return A static label or `unknown`.
    constexpr const char* ReasonName(bjit::guest::StopReason reason)
    {
        switch (reason)
        {
        case bjit::guest::StopReason::None:
            return "none";
        case bjit::guest::StopReason::Fault:
            return "fault";
        case bjit::guest::StopReason::UnsupportedInstruction:
            return "unsupported instruction";
        case bjit::guest::StopReason::UndecodableInstruction:
            return "undecodable instruction";
        case bjit::guest::StopReason::KernelCall:
            return "kernel call";
        case bjit::guest::StopReason::InvalidTarget:
            return "jump outside loaded code";
        case bjit::guest::StopReason::ThreadExit:
            return "thread exit";
        case bjit::guest::StopReason::Terminated:
            return "terminated";
        }
        return "unknown";
    }

    /// Logs a stopped thread's registers and any fault or unresolved kernel call.
    ///
    /// @param stop Final guest state reported by the translator.
    void PrintStop(const bjit::guest::StopInfo& stop)
    {
        std::string detail;
        if (stop.Reason == bjit::guest::StopReason::KernelCall)
        {
            const std::string_view name = bkrnl::ExportName(stop.KernelOrdinal);
            detail = std::format(", ordinal {} ({})", stop.KernelOrdinal, name.empty() ? "unknown" : name);
        }
        else if (stop.Reason == bjit::guest::StopReason::Fault)
        {
            detail = std::format(", fault at {:#010x}", stop.FaultAddress);
        }
        const bjit::guest::RegisterState& r = stop.Registers;
        runner::LogLine("title: stopped: {}{}, thread {}, eip {:#010x} {}", ReasonName(stop.Reason), detail, stop.Thread, r.EIP, stop.Instruction);
        runner::LogLine("title: eax {:08x} ecx {:08x} edx {:08x} ebx {:08x}", r.EAX, r.ECX, r.EDX, r.EBX);
        runner::LogLine("title: esp {:08x} ebp {:08x} esi {:08x} edi {:08x}", r.ESP, r.EBP, r.ESI, r.EDI);
    }
}

namespace
{
    /// Parses arguments and owns the subsystems for one run.
    ///
    /// @param argc Argument count including the program name.
    /// @param argv Original process arguments, also passed to a requested restart.
    /// @return Success for normal exit or a diagnostic request, failure for invalid options or startup errors.
    int RunGame(int argc, char** argv)
    {
        const auto line = runner::CommandLine::Parse(std::span<const char* const>(argv + 1, argv + argc));
        if (!line)
        {
            runner::WriteLine(std::format("bRunner: {}\n\n{}", line.error(), runner::CommandLine::GetUsage()));
            return EXIT_FAILURE;
        }
        if (line->ShowHelp)
        {
            std::print("{}", runner::CommandLine::GetUsage());
            return EXIT_SUCCESS;
        }
        if (line->ShowVersion)
        {
            std::println("bRunner {} (bJIT {}, bKRNL {})", RUNNER_VERSION, bjit::GetVersion(), bkrnl::GetVersion());
            return EXIT_SUCCESS;
        }
        for (const std::filesystem::path& adopted : runner::platform::AdoptBlackoutData())
        {
            runner::LogLine("data: moved to {}", adopted.string());
        }
        runner::Context& runner = runner::GetRunner();
        runner.Options = line->Options;
#ifndef __ANDROID__
        if (!line->GameGiven && !runner::platform::PickGame(runner.Options.Game))
            return EXIT_SUCCESS;
#endif
        if (runner.Options.Debugger)
        {
            runner.Options.Magnum = "off";
            runner.Options.TranslationRules = false;
        }
        runner.Log = [](std::string_view text)
        {
            runner::WriteLine(text);
            runner::PublishLine(runner::LogSource::Module, 0, text);
        };
        const runner::RunnerOptions& options = runner.Options;
        auto disc = runner::game::GameDisc::Open(options.Game);
        if (!disc)
        {
            runner::LogLine("bRunner: {}", disc.error().Message);
            return EXIT_FAILURE;
        }
        if (options.TitleAddressing != "automatic")
        {
            const auto mode = options.TitleAddressing == "based" ? bjit::guest::Addressing::Based : bjit::guest::Addressing::Identity;
            if (auto set = bjit::guest::SetAddressing(mode); !set)
            {
                runner::LogLine("bRunner: {}", set.error().Message);
                return EXIT_FAILURE;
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
        runner.Logs = &logs;
        try
        {
            bjit::guest::Machine machine;
            runner.Machine = &machine;
            if (options.Debugger)
            {
                if (auto enabled = machine.EnableDebugger(); !enabled)
                {
                    runner::LogLine("bRunner: {}", enabled.error().Message);
                    return EXIT_FAILURE;
                }
                runner::LogLine("debugger: guest instruction probes enabled");
            }
            logs.Attach(&machine);
            if (auto loaded = disc->LoadExecutable(machine); !loaded)
            {
                runner::LogLine("bRunner: {}", loaded.error().Message);
                return EXIT_FAILURE;
            }
            const std::optional<runner::Revision> revision = runner::game::Identify(*machine.GetExecutable());
            if (!revision)
            {
                runner::LogLine("bRunner: {}: not a USA or European release of BLACK", options.Game.string());
                return EXIT_FAILURE;
            }
            runner.Release = *revision;
            runner.RunnerVersion = RUNNER_VERSION;
#ifdef NDEBUG
            runner.DebugBuild = false;
#else
            runner.DebugBuild = true;
#endif
            runner::LogLine("title: BLACK {}", *revision == runner::Revision::USA ? "USA" : "Europe");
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
            const bool paced = !options.Uncapped;
            // Twice the console's 640x480 to start with; the image scales to the window.
            const auto window = runner::platform::Window::Create("bRunner", { 1280, 960 });
            runner.Window = window.get();
            // The NV2A layer and the renderer's backend work apart from the title, each on a
            // thread of its own where the processor has the threads for it, or else sharing
            // one; with none, on the title's threads.
            const std::uint32_t gpuThreads = options.GPUThreads;
            std::string_view placement = "NV2A and renderer on title threads";
            if (gpuThreads == 2)
            {
                placement = "NV2A and renderer threads separate";
            }
            else if (gpuThreads == 1)
            {
                placement = "NV2A and renderer on one thread";
            }
            runner::LogLine("graphics: {}", placement);
            const auto renderer = runner::render::CreateRenderer(window.get(), paced, gpuThreads == 2);
            runner.Renderer = renderer.get();
            runner::nv2a::GPU gpu(*renderer, runner::platform::GetCacheDirectory());
            runner.GPU = &gpu;
            // Declared before the Direct3D replacement, so that the title stops before the
            // layer's last work is done.
            runner::nv2a::GPUThread gpuThread(gpu, gpuThreads >= 1);
            runner.GPUThread = &gpuThread;
            // The output opens first: the console's audio setting reports its speakers.
            runner::apu::Mixer mixer;
            runner.Mixer = &mixer;
            const auto audio = runner::platform::AudioOutput::Open(mixer);
            runner.AudioOutput = audio.get();
            mixer.SetSurround(audio->GetChannels() >= runner::apu::SpeakerCount);
            // Opened on the main thread, whose event loop keeps the controllers current.
            const auto gamepads = runner::platform::Gamepads::Open();
            runner.Gamepads = gamepads.get();
            bkrnl::KernelOptions kernelOptions;
            kernelOptions.Speakers = mixer.IsSurround() ? bkrnl::SpeakerLayout::Surround : bkrnl::SpeakerLayout::Stereo;
            kernelOptions.DiscRoot = disc->GetFolder();
            kernelOptions.Disc = disc->GetImage();
            kernelOptions.StorageRoot = options.HardDisk;
            kernelOptions.Log = logs.KernelSink();
            kernelOptions.LogCategories = logs.GetKernelCategories();
            // A widescreen TV shows the console's picture, whatever its pixels, at 16:9, as the
            // titles that heed its setting draw for.
            const float displayAspect = kernelOptions.Widescreen ? 16.f / 9.f : 4.f / 3.f;
            renderer->SetDisplayAspect(displayAspect);
            if (window)
            {
                window->SetPictureAspect(displayAspect);
            }
            auto kernel = bkrnl::Kernel::Attach(machine, std::move(kernelOptions));
            if (!kernel)
            {
                runner::LogLine("bRunner: {}", kernel.error().Message);
                return EXIT_FAILURE;
            }
            runner.Kernel = &*kernel;
            logs.Attach(&*kernel);
            // Once the kernel has laid out the console's memory. Untracked, textures are
            // checked by their contents and vertices streamed, as hosts without tracking do.
            if (options.WriteTracking)
            {
                gpu.WatchWrites(machine);
            }
            // Declared after the kernel, so that it stops the title before the kernel goes.
            runner::d3d::Direct3D direct3D(machine, *kernel, gpuThread, paced);
            runner.Direct3D = &direct3D;
            runner::dsound::DirectSound directSound(machine, *kernel, mixer);
            runner.DirectSound = &directSound;
            runner::xinput::XInput xinput(machine, *kernel, gamepads.get());
            runner.XInput = &xinput;
            runner::InputControl input(window.get(), gamepads.get(), xinput);
            runner.Input = &input;
            runner.Disc = &*disc;
            runner::SoundControl sound(mixer, *audio, *kernel);
            runner.Sound = &sound;
            runner::PresentationControl presentation(machine, window.get(), *renderer, gpu, *audio, direct3D, !paced);
            runner.Presentation = &presentation;
            // Last, with the runner whole, and declared after its parts, so that it stops
            // before they go. It fixes what the game assumed of the console and loads the mods.
            const std::optional<runner::runtime::Runtime> runtime = runner::runtime::Runtime::Start(runner);
            // With the game's clock following the frames' time, frames wait for the display
            // rather than for the console's presentation interval.
            direct3D.SetPaced(paced && !runner.FrameTime);
            runner::LogLine("timing: {}", runner.FrameTime ? "game clock per frame, display-paced" : "console frame rate");
            if (auto started = kernel->Start(); !started)
            {
                runner::LogLine("bRunner: {}", started.error().Message);
                return EXIT_FAILURE;
            }
            if (window)
            {
                window->SetTitle(std::format("bRunner - BLACK ({})", *revision == runner::Revision::USA ? "USA" : "Europe"));
            }
            // The title runs on threads of its own; the main thread serves the window until the
            // title stops or the user closes it.
            std::optional<bjit::Result<bjit::guest::StopInfo>> stop;
            if (window)
            {
                std::thread waiter([&]
                {
                    runner::platform::NameThisThread("Stop Waiter");
                    stop = machine.WaitForStop();
                    window->Stop();
                });
                if (window->Run())
                {
                    // A title held in the background would not reach its next stop.
                    presentation.Release();
                    machine.RequestStop();
                }
                waiter.join();
            }
            else
            {
                stop = machine.WaitForStop();
            }
            // Runtime destructors can still enter the guest on this thread, after the event
            // loop and the last opportunity to resume a breakpoint have gone.
            if (auto* debugger = machine.GetDebugger())
            {
                debugger->Close();
            }
            if (!*stop)
            {
                runner::LogLine("bRunner: {}", stop->error().Message);
                return EXIT_FAILURE;
            }
            PrintStop(**stop);
            if (bjit::magnum::GetMode() != bjit::magnum::Mode::Off)
            {
                const bjit::magnum::Statistics magnum = bjit::magnum::GetStatistics();
                runner::LogLine("magnum: stores stashed {}, loads rebuilt {}", magnum.StashedStores, magnum.RebuiltLoads);
            }
        }
        catch (const std::exception& error)
        {
            runner::LogLine("bRunner: {}", error.what());
            return EXIT_FAILURE;
        }
        return EXIT_SUCCESS;
    }
}

int runner::Run(int argc, char** argv)
{
    runner::platform::IdentifyThisThread("Main Thread");
    const int status = RunGame(argc, argv);
    // Once everything of the run has gone.
    if (status == EXIT_SUCCESS && runner::platform::IsRestartRequested())
    {
        runner::LogLine("bRunner: restarting");
        return runner::platform::Restart(argc, argv);
    }
    return status;
}
