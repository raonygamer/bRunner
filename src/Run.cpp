#include "Run.hpp"
#include "CommandLine.hpp"
#include "Diagnostics.hpp"
#include "InputControl.hpp"
#include "Log.hpp"
#include "PresentationControl.hpp"
#include "Runner.hpp"
#include "SoundControl.hpp"
#include "game/GameDisc.hpp"
#include "platform/Restart.hpp"
#include "runtime/Runtime.hpp"
#include <brunner/apu/Mixer.hpp>
#include <brunner/d3d/Direct3D.hpp>
#include <brunner/dsound/DirectSound.hpp>
#include <brunner/game/Revision.hpp>
#include <brunner/nv2a/GPU.hpp>
#include <brunner/nv2a/GPUThread.hpp>
#include <brunner/platform/AudioOutput.hpp>
#include <brunner/platform/Gamepads.hpp>
#include <brunner/platform/Paths.hpp>
#include <brunner/platform/ThreadName.hpp>
#include <brunner/platform/Window.hpp>
#include <brunner/render/RendererFactory.hpp>
#include <brunner/xinput/XInput.hpp>

#include <bjit/Magnum.hpp>
#include <bjit/Recompiler.hpp>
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
        std::print("BLACK stopped: {}", reasonName(stop.Reason));
        if (stop.Reason == bjit::StopReason::KernelCall)
        {
            const std::string_view name = bkrnl::exportName(stop.KernelOrdinal);
            std::print(" (ordinal {}, {})", stop.KernelOrdinal, name.empty() ? "unknown" : name);
        }
        else if (stop.Reason == bjit::StopReason::Fault)
        {
            std::print(" (at {:#010x})", stop.FaultAddress);
        }
        const bjit::RegisterState& r = stop.Registers;
        std::println(" on thread {} at {:#010x} {}", stop.Thread, r.EIP, stop.Instruction);
        std::println("  eax {:08x}  ecx {:08x}  edx {:08x}  ebx {:08x}", r.EAX, r.ECX, r.EDX, r.EBX);
        std::println("  esp {:08x}  ebp {:08x}  esi {:08x}  edi {:08x}", r.ESP, r.EBP, r.ESI, r.EDI);
    }
}

namespace
{
    int runGame(int argc, char** argv)
    {
        const auto line = brunner::CommandLine::parse(std::span<const char* const>(argv + 1, argv + argc));
        if (!line)
        {
            std::println(stderr, "bRunner: {}\n\n{}", line.error(), brunner::CommandLine::usage());
            return EXIT_FAILURE;
        }
        if (line->ShowHelp)
        {
            std::print("{}", brunner::CommandLine::usage());
            return EXIT_SUCCESS;
        }
        if (line->ShowVersion)
        {
            std::println("bRunner {} (bJIT {}, bKRNL {})", BRUNNER_VERSION, bjit::version(), bkrnl::version());
            return EXIT_SUCCESS;
        }
        for (const std::filesystem::path& adopted : brunner::platform::adoptBlackoutData())
        {
            brunner::logLine("moved Blackout's data to {}", adopted.string());
        }
        brunner::RunnerContext& runner = brunner::runner();
        runner.Options = line->Options;
        runner.Log = [](std::string_view text)
        {
            brunner::logLine("{}", text);
        };
        const brunner::RunnerOptions& options = runner.Options;
        auto disc = brunner::game::GameDisc::open(options.Game);
        if (!disc)
        {
            std::println(stderr, "bRunner: {}", disc.error().Message);
            return EXIT_FAILURE;
        }
        if (options.TitleAddressing != "automatic")
        {
            const auto mode = options.TitleAddressing == "based" ? bjit::TitleAddressing::Based : bjit::TitleAddressing::Identity;
            if (auto set = bjit::setTitleAddressing(mode); !set)
            {
                std::println(stderr, "bRunner: {}", set.error().Message);
                return EXIT_FAILURE;
            }
        }
        if (options.Magnum == "translation")
        {
            bjit::magnum::setMode(bjit::magnum::Mode::AtTranslation);
            brunner::logLine("magnum: optimizing blocks as they are translated");
        }
        else if (options.Magnum == "background")
        {
            bjit::magnum::setMode(bjit::magnum::Mode::InBackground);
            brunner::logLine("magnum: optimizing hot blocks in the background");
        }
        const brunner::Diagnostics diagnostics = brunner::Diagnostics::fromCategories(options.Log);
        try
        {
            bjit::Recompiler recompiler;
            runner.Recompiler = &recompiler;
            recompiler.setLog(diagnostics.jitSink(), diagnostics.jitCategories());
            if (auto loaded = disc->loadExecutable(recompiler); !loaded)
            {
                std::println(stderr, "bRunner: {}", loaded.error().Message);
                return EXIT_FAILURE;
            }
            const std::optional<brunner::Revision> revision = brunner::game::identify(*recompiler.image());
            if (!revision)
            {
                std::println(stderr, "bRunner: {} is neither the USA nor the European release of BLACK", options.Game.string());
                return EXIT_FAILURE;
            }
            runner.Release = *revision;
            brunner::logLine("BLACK: the {} release", *revision == brunner::Revision::USA ? "USA" : "European");
            if (bjit::titleAddressing() == bjit::TitleAddressing::Based)
            {
                brunner::logLine("title memory: based at {:#x}", bjit::TitleSpace::base());
            }
            else
            {
                brunner::logLine("title memory: at its own addresses");
            }
            if (options.PerfMap && !brunner::platform::perfMapPath().empty())
            {
                if (auto described = recompiler.setCodeMap(brunner::platform::perfMapPath()); !described)
                {
                    std::println(stderr, "bRunner: {}", described.error().Message);
                }
            }
            const bool paced = !options.Uncapped;
            // Twice the console's 640x480 to start with; the image scales to the window.
            const auto window = brunner::platform::Window::create("bRunner", { 1280, 960 });
            runner.Window = window.get();
            // The NV2A layer and the renderer's backend work apart from the title, each on a
            // thread of its own where the processor has the threads for it, or else sharing
            // one; with none, on the title's threads.
            const std::uint32_t gpuThreads = options.GPUThreads;
            brunner::logLine("graphics: {}", gpuThreads == 2 ? "the NV2A layer and the renderer on threads of their own" : gpuThreads == 1 ? "the NV2A layer and the renderer on one thread"
                                                                                                                                           : "the NV2A layer and the renderer on the title's threads");
            const auto renderer = brunner::render::createRenderer(window.get(), paced, gpuThreads == 2);
            runner.Renderer = renderer.get();
            brunner::nv2a::GPU gpu(*renderer, brunner::platform::cacheDirectory());
            runner.GPU = &gpu;
            // Declared before the Direct3D replacement, so that the title stops before the
            // layer's last work is done.
            brunner::nv2a::GPUThread gpuThread(gpu, gpuThreads >= 1);
            runner.GPUThread = &gpuThread;
            // The output opens first: the console's audio setting reports its speakers.
            brunner::apu::Mixer mixer;
            runner.Mixer = &mixer;
            const auto audio = brunner::platform::AudioOutput::open(mixer);
            runner.AudioOutput = audio.get();
            mixer.setSurround(audio->channels() >= brunner::apu::SpeakerCount);
            // Opened on the main thread, whose event loop keeps the controllers current.
            const auto gamepads = brunner::platform::Gamepads::open();
            runner.Gamepads = gamepads.get();
            bkrnl::KernelOptions kernelOptions;
            kernelOptions.Speakers = mixer.surround() ? bkrnl::SpeakerLayout::Surround : bkrnl::SpeakerLayout::Stereo;
            kernelOptions.DiscRoot = disc->folder();
            kernelOptions.Disc = disc->image();
            kernelOptions.StorageRoot = options.HardDisk;
            kernelOptions.Log = diagnostics.kernelSink();
            kernelOptions.LogCategories = diagnostics.kernelCategories();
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
                std::println(stderr, "bRunner: {}", kernel.error().Message);
                return EXIT_FAILURE;
            }
            runner.Kernel = &*kernel;
            // Once the kernel has laid out the console's memory. Untracked, textures are
            // checked by their contents and vertices streamed, as hosts without tracking do.
            if (options.WriteTracking)
            {
                gpu.watchWrites(recompiler);
            }
            // Declared after the kernel, so that it stops the title before the kernel goes.
            brunner::d3d::Direct3D direct3D(recompiler, *kernel, gpuThread, paced);
            runner.Direct3D = &direct3D;
            brunner::dsound::DirectSound directSound(recompiler, *kernel, mixer);
            runner.DirectSound = &directSound;
            brunner::xinput::XInput xinput(recompiler, *kernel, gamepads.get());
            runner.XInput = &xinput;
            brunner::InputControl input(window.get(), gamepads.get(), xinput);
            runner.Input = &input;
            runner.Disc = &*disc;
            brunner::SoundControl sound(mixer, *audio, *kernel);
            runner.Sound = &sound;
            brunner::PresentationControl presentation(recompiler, window.get(), *renderer, gpu, *audio, direct3D, !paced);
            runner.Presentation = &presentation;
            // Last, with the runner whole, and declared after its parts, so that it stops
            // before they go. It fixes what the game assumed of the console and loads the mods.
            const std::optional<brunner::runtime::Runtime> runtime = brunner::runtime::Runtime::start(runner);
            // With the game's clock following the frames' time, frames wait for the display
            // rather than for the console's presentation interval.
            direct3D.setPaced(paced && !runner.FrameTime);
            brunner::logLine("timing: {}", runner.FrameTime ? "the game's clock follows the frames, which the display paces" : "the console's frame rate");
            if (auto started = kernel->start(); !started)
            {
                std::println(stderr, "bRunner: {}", started.error().Message);
                return EXIT_FAILURE;
            }
            if (window)
            {
                window->setTitle(std::format("bRunner - BLACK ({})", *revision == brunner::Revision::USA ? "USA" : "Europe"));
            }
            // The title runs on threads of its own; the main thread serves the window until the
            // title stops or the user closes it.
            std::optional<bjit::Result<bjit::StopInfo>> stop;
            if (window)
            {
                std::thread waiter([&]
                {
                    brunner::platform::nameThisThread("Stop Waiter");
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
                std::println(stderr, "bRunner: {}", stop->error().Message);
                return EXIT_FAILURE;
            }
            printStop(**stop);
            if (bjit::magnum::mode() != bjit::magnum::Mode::Off)
            {
                const bjit::magnum::Statistics magnum = bjit::magnum::statistics();
                brunner::logLine("magnum: {} stack stores stashed, {} loads rebuilt, {} hot blocks optimized again", magnum.StashedStores, magnum.RebuiltLoads, magnum.ReoptimizedBlocks);
            }
        }
        catch (const std::exception& error)
        {
            std::println(stderr, "bRunner: {}", error.what());
            return EXIT_FAILURE;
        }
        return EXIT_SUCCESS;
    }
}

int brunner::run(int argc, char** argv)
{
    const int status = runGame(argc, argv);
    // Once everything of the run has gone.
    if (status == EXIT_SUCCESS && brunner::platform::restartRequested())
    {
        brunner::logLine("restarting");
        return brunner::platform::restart(argc, argv);
    }
    return status;
}
