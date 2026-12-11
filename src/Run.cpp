#include "Run.hpp"
#include "CommandLine.hpp"
#include "Diagnostics.hpp"
#include "InputControl.hpp"
#include "Log.hpp"
#include "LogControl.hpp"
#include "PresentationControl.hpp"
#include "Runner.hpp"
#include "SoundControl.hpp"
#include "game/GameDisc.hpp"
#include "platform/Restart.hpp"
#include "runtime/Runtime.hpp"
#include <runner/apu/Mixer.hpp>
#include <runner/d3d/Direct3D.hpp>
#include <runner/dsound/DirectSound.hpp>
#include <runner/game/Revision.hpp>
#include <runner/nv2a/GPU.hpp>
#include <runner/nv2a/GPUThread.hpp>
#include <runner/platform/AudioOutput.hpp>
#include <runner/platform/Gamepads.hpp>
#include <runner/platform/Paths.hpp>
#include <runner/platform/ThreadName.hpp>
#include <runner/platform/Window.hpp>
#include <runner/render/RendererFactory.hpp>
#include <runner/xinput/XInput.hpp>

#include <bjit/Magnum.hpp>
#include <bjit/Recompiler.hpp>
#include <bjit/Throughput.hpp>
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
    constexpr const char* reasonName(bjit::StopReason reason)
    {
        switch (reason)
        {
        case bjit::StopReason::None:
            return "none";
        case bjit::StopReason::Fault:
            return "fault";
        case bjit::StopReason::UnsupportedInstruction:
            return "unsupported instruction";
        case bjit::StopReason::UndecodableInstruction:
            return "undecodable instruction";
        case bjit::StopReason::KernelCall:
            return "kernel call";
        case bjit::StopReason::InvalidTarget:
            return "jump outside loaded code";
        case bjit::StopReason::ThreadExit:
            return "thread exit";
        case bjit::StopReason::Terminated:
            return "terminated";
        }
        return "unknown";
    }

    void printStop(const bjit::StopInfo& stop)
    {
        std::string detail;
        if (stop.Reason == bjit::StopReason::KernelCall)
        {
            const std::string_view name = bkrnl::exportName(stop.KernelOrdinal);
            detail = std::format(", ordinal {} ({})", stop.KernelOrdinal, name.empty() ? "unknown" : name);
        }
        else if (stop.Reason == bjit::StopReason::Fault)
        {
            detail = std::format(", fault at {:#010x}", stop.FaultAddress);
        }
        const bjit::RegisterState& r = stop.Registers;
        runner::logLine("title: stopped: {}{}, thread {}, eip {:#010x} {}", reasonName(stop.Reason), detail, stop.Thread, r.EIP, stop.Instruction);
        runner::logLine("title: eax {:08x} ecx {:08x} edx {:08x} ebx {:08x}", r.EAX, r.ECX, r.EDX, r.EBX);
        runner::logLine("title: esp {:08x} ebp {:08x} esi {:08x} edi {:08x}", r.ESP, r.EBP, r.ESI, r.EDI);
    }
}

namespace
{
    int runGame(int argc, char** argv)
    {
        const auto line = runner::CommandLine::parse(std::span<const char* const>(argv + 1, argv + argc));
        if (!line)
        {
            runner::writeLine(std::format("bRunner: {}\n\n{}", line.error(), runner::CommandLine::usage()));
            return EXIT_FAILURE;
        }
        if (line->ShowHelp)
        {
            std::print("{}", runner::CommandLine::usage());
            return EXIT_SUCCESS;
        }
        if (line->ShowVersion)
        {
            std::println("bRunner {} (bJIT {}, bKRNL {})", RUNNER_VERSION, bjit::version(), bkrnl::version());
            return EXIT_SUCCESS;
        }
        for (const std::filesystem::path& adopted : runner::platform::adoptBlackoutData())
        {
            runner::logLine("data: moved to {}", adopted.string());
        }
        runner::Context& runner = runner::runner();
        runner.Options = line->Options;
        runner.Log = [](std::string_view text)
        {
            runner::writeLine(text);
            runner::publishLine(runner::LogSource::Module, 0, text);
        };
        const runner::RunnerOptions& options = runner.Options;
        auto disc = runner::game::GameDisc::open(options.Game);
        if (!disc)
        {
            runner::logLine("bRunner: {}", disc.error().Message);
            return EXIT_FAILURE;
        }
        if (options.TitleAddressing != "automatic")
        {
            const auto mode = options.TitleAddressing == "based" ? bjit::GuestAddressing::Based : bjit::GuestAddressing::Identity;
            if (auto set = bjit::setGuestAddressing(mode); !set)
            {
                runner::logLine("bRunner: {}", set.error().Message);
                return EXIT_FAILURE;
            }
        }
        if (options.Magnum == "off")
        {
            bjit::magnum::setMode(bjit::magnum::Mode::Off);
            runner::logLine("magnum: off");
        }
        else if (options.Magnum == "translation")
        {
            bjit::magnum::setMode(bjit::magnum::Mode::AtTranslation);
            runner::logLine("magnum: inline");
        }
        else if (options.Magnum == "background")
        {
            bjit::magnum::setMode(bjit::magnum::Mode::InBackground);
            runner::logLine("magnum: background, hot blocks");
        }
        if (!options.Coherence.empty())
        {
            bjit::setExecutionMode(bjit::ExecutionMode::Lowered);
            bjit::setCoherenceReference(bjit::CoherenceReference::Interpreted);
            if (!options.CoherenceCapture.empty())
            {
                bjit::setCoherenceCapture(options.CoherenceCapture);
            }
            runner::logLine("bjit: lowered, checked against the interpreter");
        }
        if (!options.BlockComparison.empty())
        {
            bjit::setExecutionMode(bjit::ExecutionMode::Lowered);
            bjit::setBlockComparison(bjit::BlockComparison::Direct);
            runner::logLine("bjit: lowered, compared with direct translation");
        }
        // Checked or compared, the title runs lowered.
        const bool examined = !options.Coherence.empty() || !options.BlockComparison.empty();
        if (!examined && options.Interpreted)
        {
            bjit::setExecutionMode(bjit::ExecutionMode::Interpreted);
            runner::logLine("bjit: interpreted");
        }
        else if (!examined && options.Lowered)
        {
            bjit::setExecutionMode(bjit::ExecutionMode::Lowered);
            runner::logLine("bjit: lowered");
        }
        if (options.UnsafeX87)
        {
            bjit::setUnsafeX87(true);
            runner::logLine("bjit: unsafe x87, nothing kept from host code");
        }
        // The names of the lowering's optimizations in a mask, for the log.
        const auto namesOf = [](bjit::LoweringOptimizations optimizations)
        {
            std::string names;
            for (bjit::LoweringOptimizations bit = 1; bit != 0 && bit <= bjit::AllLoweringOptimizations; bit <<= 1)
            {
                if ((optimizations & bit) != 0)
                {
                    names += names.empty() ? "" : ", ";
                    names += bjit::loweringOptimizationName(static_cast<bjit::LoweringOptimization>(bit));
                }
            }
            return names;
        };
        if (line->LoweringWithout != 0 || line->LoweringWith != 0)
        {
            bjit::setLoweringOptimizations((bjit::DefaultLoweringOptimizations | line->LoweringWith) & ~line->LoweringWithout);
        }
        if (line->LoweringWithout != 0)
        {
            runner::logLine("bjit: lowering without {}", namesOf(line->LoweringWithout));
        }
        if (line->LoweringWith != 0)
        {
            runner::logLine("bjit: lowering with {}", namesOf(line->LoweringWith));
        }
        if (line->LoweringExpandAll)
        {
            bjit::setLoweringExpansion(bjit::LoweringExpansion::All);
            runner::logLine("bjit: lowering expands all");
        }
        // What coherence checks and block comparisons find goes to standard error whatever
        // else is logged.
        std::string categories = options.Log;
        if (!options.Coherence.empty())
        {
            categories += ",coherence";
        }
        if (!options.BlockComparison.empty())
        {
            categories += ",comparison";
        }
        const runner::Diagnostics diagnostics = runner::Diagnostics::fromCategories(categories);
        // Before the libraries, whose logs it receives, and after which it goes.
        runner::LogControl logs(diagnostics);
        runner.Logs = &logs;
        try
        {
            bjit::Recompiler recompiler;
            runner.Recompiler = &recompiler;
            logs.attach(&recompiler);
            if (auto loaded = disc->loadExecutable(recompiler); !loaded)
            {
                runner::logLine("bRunner: {}", loaded.error().Message);
                return EXIT_FAILURE;
            }
            const std::optional<runner::Revision> revision = runner::game::identify(*recompiler.image());
            if (!revision)
            {
                runner::logLine("bRunner: {}: not a USA or European release of BLACK", options.Game.string());
                return EXIT_FAILURE;
            }
            runner.Release = *revision;
            runner.RunnerVersion = RUNNER_VERSION;
            runner::logLine("title: BLACK {}", *revision == runner::Revision::USA ? "USA" : "Europe");
            if (bjit::guestAddressing() == bjit::GuestAddressing::Based)
            {
                runner::logLine("memory: title based at {:#x}", bjit::GuestSpace::base());
            }
            else
            {
                runner::logLine("memory: title at native addresses");
            }
            if (options.PerfMap && !runner::platform::perfMapPath().empty())
            {
                if (auto described = recompiler.setCodeMap(runner::platform::perfMapPath()); !described)
                {
                    runner::logLine("bRunner: {}", described.error().Message);
                }
            }
            if (!options.TranslationDump.empty())
            {
                if (auto dumping = recompiler.setTranslationDump(options.TranslationDump); !dumping)
                {
                    runner::logLine("bRunner: {}", dumping.error().Message);
                }
            }
            const bool paced = !options.Uncapped;
            // Twice the console's 640x480 to start with; the image scales to the window.
            const auto window = runner::platform::Window::create("bRunner", { 1280, 960 });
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
            runner::logLine("graphics: {}", placement);
            const auto renderer = runner::render::createRenderer(window.get(), paced, gpuThreads == 2);
            runner.Renderer = renderer.get();
            runner::nv2a::GPU gpu(*renderer, runner::platform::cacheDirectory());
            runner.GPU = &gpu;
            // Declared before the Direct3D replacement, so that the title stops before the
            // layer's last work is done.
            runner::nv2a::GPUThread gpuThread(gpu, gpuThreads >= 1);
            runner.GPUThread = &gpuThread;
            // The output opens first: the console's audio setting reports its speakers.
            runner::apu::Mixer mixer;
            runner.Mixer = &mixer;
            const auto audio = runner::platform::AudioOutput::open(mixer);
            runner.AudioOutput = audio.get();
            mixer.setSurround(audio->channels() >= runner::apu::SpeakerCount);
            // Opened on the main thread, whose event loop keeps the controllers current.
            const auto gamepads = runner::platform::Gamepads::open();
            runner.Gamepads = gamepads.get();
            bkrnl::KernelOptions kernelOptions;
            kernelOptions.Speakers = mixer.surround() ? bkrnl::SpeakerLayout::Surround : bkrnl::SpeakerLayout::Stereo;
            kernelOptions.DiscRoot = disc->folder();
            kernelOptions.Disc = disc->image();
            kernelOptions.StorageRoot = options.HardDisk;
            kernelOptions.Log = logs.kernelSink();
            kernelOptions.LogCategories = logs.kernelCategories();
            // A widescreen TV shows the console's picture, whatever its pixels, at 16:9, as the
            // titles that heed its setting draw for.
            const float displayAspect = kernelOptions.Widescreen ? 16.f / 9.f : 4.f / 3.f;
            renderer->setDisplayAspect(displayAspect);
            if (window)
            {
                window->setPictureAspect(displayAspect);
            }
            auto kernel = bkrnl::Kernel::attach(recompiler, std::move(kernelOptions));
            if (!kernel)
            {
                runner::logLine("bRunner: {}", kernel.error().Message);
                return EXIT_FAILURE;
            }
            runner.Kernel = &*kernel;
            logs.attach(&*kernel);
            // Once the kernel has laid out the console's memory. Untracked, textures are
            // checked by their contents and vertices streamed, as hosts without tracking do.
            if (options.WriteTracking)
            {
                gpu.watchWrites(recompiler);
            }
            // Declared after the kernel, so that it stops the title before the kernel goes.
            runner::d3d::Direct3D direct3D(recompiler, *kernel, gpuThread, paced);
            runner.Direct3D = &direct3D;
            runner::dsound::DirectSound directSound(recompiler, *kernel, mixer);
            runner.DirectSound = &directSound;
            runner::xinput::XInput xinput(recompiler, *kernel, gamepads.get());
            runner.XInput = &xinput;
            runner::InputControl input(window.get(), gamepads.get(), xinput);
            runner.Input = &input;
            runner.Disc = &*disc;
            runner::SoundControl sound(mixer, *audio, *kernel);
            runner.Sound = &sound;
            runner::PresentationControl presentation(recompiler, window.get(), *renderer, gpu, *audio, direct3D, !paced);
            runner.Presentation = &presentation;
            // Last, with the runner whole, and declared after its parts, so that it stops
            // before they go. It fixes what the game assumed of the console and loads the mods.
            const std::optional<runner::runtime::Runtime> runtime = runner::runtime::Runtime::start(runner);
            // With the game's clock following the frames' time, frames wait for the display
            // rather than for the console's presentation interval.
            direct3D.setPaced(paced && !runner.FrameTime);
            runner::logLine("timing: {}", runner.FrameTime ? "game clock per frame, display-paced" : "console frame rate");
            if (auto started = kernel->start(); !started)
            {
                runner::logLine("bRunner: {}", started.error().Message);
                return EXIT_FAILURE;
            }
            if (window)
            {
                window->setTitle(std::format("bRunner - BLACK ({})", *revision == runner::Revision::USA ? "USA" : "Europe"));
            }
            // The title runs on threads of its own; the main thread serves the window until the
            // title stops or the user closes it.
            std::optional<bjit::Result<bjit::StopInfo>> stop;
            if (window)
            {
                std::thread waiter([&]
                {
                    runner::platform::nameThisThread("Stop Waiter");
                    stop = recompiler.waitForStop();
                    window->stop();
                });
                if (window->run())
                {
                    // A title held in the background would not reach its next stop.
                    presentation.release();
                    recompiler.requestStop();
                }
                waiter.join();
            }
            else
            {
                stop = recompiler.waitForStop();
            }
            if (!*stop)
            {
                runner::logLine("bRunner: {}", stop->error().Message);
                return EXIT_FAILURE;
            }
            printStop(**stop);
            if (bjit::magnum::mode() != bjit::magnum::Mode::Off)
            {
                const bjit::magnum::Statistics magnum = bjit::magnum::statistics();
                runner::logLine("magnum: stores stashed {}, loads rebuilt {}, hot blocks reoptimized {}", magnum.StashedStores, magnum.RebuiltLoads, magnum.ReoptimizedBlocks);
            }
            if (const bjit::TranslationThroughput translated = bjit::translationThroughput(); translated.Blocks != 0 && translated.Nanoseconds != 0)
            {
                const double whole = static_cast<double>(translated.Nanoseconds);
                runner::logLine("bjit: translated {} blocks, {:.1f} KB in {:.1f} ms, {:.0f} blocks/s", translated.Blocks, static_cast<double>(translated.GuestBytes) / 1024.0, whole / 1e6, static_cast<double>(translated.Blocks) * 1e9 / whole);
            }
        }
        catch (const std::exception& error)
        {
            runner::logLine("bRunner: {}", error.what());
            return EXIT_FAILURE;
        }
        return EXIT_SUCCESS;
    }
}

int runner::run(int argc, char** argv)
{
    const int status = runGame(argc, argv);
    // Once everything of the run has gone.
    if (status == EXIT_SUCCESS && runner::platform::restartRequested())
    {
        runner::logLine("bRunner: restarting");
        return runner::platform::restart(argc, argv);
    }
    return status;
}
