#include "Diagnostics.hpp"
#include "Log.hpp"
#include "apu/Mixer.hpp"
#include "d3d/Direct3D.hpp"
#include "dsound/DirectSound.hpp"
#include "frontend/FilmSkip.hpp"
#include "game/Revision.hpp"
#include "hooks/MidHooks.hpp"
#include "nv2a/GPU.hpp"
#include "nv2a/GPUThread.hpp"
#include "platform/AudioOutput.hpp"
#include "platform/Gamepads.hpp"
#include "platform/Paths.hpp"
#include "platform/Window.hpp"
#include "render/RendererFactory.hpp"
#include "runtime/fixes/GameFixes.hpp"
#include "xinput/XInput.hpp"

#include <bjit/Magnum.hpp>
#include <bjit/Recompiler.hpp>
#include <bkrnl/Kernel.hpp>

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <optional>
#include <print>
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

    // Where the title's hard disk lives: the platform's per-user data folder.
    std::filesystem::path defaultStorageRoot()
    {
#ifdef _WIN32
        if (const char* appData = std::getenv("LOCALAPPDATA"))
        {
            return std::filesystem::path(appData) / "bRunner" / "Storage";
        }
#else
        if (const char* dataHome = std::getenv("XDG_DATA_HOME"); dataHome && *dataHome)
        {
            return std::filesystem::path(dataHome) / "brunner" / "storage";
        }
        if (const char* home = std::getenv("HOME"))
        {
            return std::filesystem::path(home) / ".local" / "share" / "brunner" / "storage";
        }
#endif
        return std::filesystem::current_path() / "storage";
    }

    // The threads the NV2A layer and the renderer's backend work on apart from the title's:
    // one each where the processor runs enough threads at once for the title's busiest
    // two, its audio and the window's besides, or one for both. BRUNNER_GPU_THREADS
    // chooses 2, 1 or 0.
    std::uint32_t graphicsThreads()
    {
        if (const char* setting = std::getenv("BRUNNER_GPU_THREADS"); setting && *setting)
        {
            const std::string_view value(setting);
            if (value == "0" || value == "1" || value == "2")
            {
                return static_cast<std::uint32_t>(value[0] - '0');
            }
            brunner::logLine("BRUNNER_GPU_THREADS is 0, 1 or 2, not {}", value);
        }
        return std::thread::hardware_concurrency() >= 6 ? 2 : 1;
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

int main(int argc, char** argv)
{
    if (argc == 2 && std::string_view(argv[1]) == "--version")
    {
        std::println("bRunner {} (bJIT {}, bKRNL {})", BRUNNER_VERSION, bjit::version(), bkrnl::version());
        return EXIT_SUCCESS;
    }
    for (const std::filesystem::path& adopted : brunner::platform::adoptBlackoutData())
    {
        brunner::logLine("moved Blackout's data to {}", adopted.string());
    }
    std::filesystem::path storageRoot = defaultStorageRoot();
    std::filesystem::path xbe;
    for (int i = 1; i < argc; i++)
    {
        const std::string_view argument = argv[i];
        if (argument == "--storage" && i + 1 < argc)
        {
            storageRoot = argv[++i];
        }
        else if (xbe.empty())
        {
            xbe = argv[i];
        }
        else
        {
            std::println(stderr, "usage: brunner [--storage <folder for the hard disk>] [path to BLACK's default.xbe]");
            return EXIT_FAILURE;
        }
    }
    // Without one, the game is the disc's files beside brunner.
    if (xbe.empty())
    {
        xbe = brunner::platform::executableDirectory() / "default.xbe";
    }
    // For testing and measuring: BRUNNER_TITLE_ADDRESSING=based places the title's memory
    // in an arena of its own even where its own addresses are free, and identity requires them.
    if (const char* addressing = std::getenv("BRUNNER_TITLE_ADDRESSING"); addressing && *addressing)
    {
        const std::string_view name = addressing;
        const auto mode = name == "based" ? bjit::TitleAddressing::Based : name == "identity" ? bjit::TitleAddressing::Identity
                                                                                              : bjit::TitleAddressing::Automatic;
        if (auto set = bjit::setTitleAddressing(mode); !set)
        {
            std::println(stderr, "bRunner: {}", set.error().Message);
            return EXIT_FAILURE;
        }
    }
    // For measuring: BRUNNER_MAGNUM=1 has bJIT's optimizer rewrite blocks as they are
    // first translated, and BRUNNER_MAGNUM=background the hot ones, on a thread of its own.
    if (const char* magnum = std::getenv("BRUNNER_MAGNUM"); magnum && std::string_view(magnum) == "1")
    {
        bjit::magnum::setMode(bjit::magnum::Mode::AtTranslation);
        brunner::logLine("magnum: optimizing blocks as they are translated");
    }
    else if (magnum && std::string_view(magnum) == "background")
    {
        bjit::magnum::setMode(bjit::magnum::Mode::InBackground);
        brunner::logLine("magnum: optimizing hot blocks in the background");
    }
    const brunner::Diagnostics diagnostics = brunner::Diagnostics::fromEnvironment();
    try
    {
        bjit::Recompiler recompiler;
        recompiler.setLog(diagnostics.jitSink(), diagnostics.jitCategories());
        if (auto loaded = recompiler.loadXBE(xbe); !loaded)
        {
            std::println(stderr, "bRunner: {}", loaded.error().Message);
            return EXIT_FAILURE;
        }
        const std::optional<brunner::game::Revision> revision = brunner::game::identify(*recompiler.image());
        if (!revision)
        {
            std::println(stderr, "bRunner: {} is neither the USA nor the European release of BLACK", xbe.string());
            return EXIT_FAILURE;
        }
        brunner::game::select(*revision);
        brunner::logLine("BLACK: the {} release", *revision == brunner::game::Revision::USA ? "USA" : "European");
        if (bjit::titleAddressing() == bjit::TitleAddressing::Based)
        {
            brunner::logLine("title memory: based at {:#x}", bjit::TitleSpace::base());
        }
        else
        {
            brunner::logLine("title memory: at its own addresses");
        }
        // For profiling: BRUNNER_PERF_MAP=1 names the title's translated code where
        // profilers look for it.
        if (const char* perfMap = std::getenv("BRUNNER_PERF_MAP"); perfMap && std::string_view(perfMap) == "1" && !brunner::platform::perfMapPath().empty())
        {
            if (auto described = recompiler.setCodeMap(brunner::platform::perfMapPath()); !described)
            {
                std::println(stderr, "bRunner: {}", described.error().Message);
            }
        }
        // Declared before the kernel, so that the title has stopped when the hooks go.
        brunner::hooks::MidHooks hooks(recompiler);
        // For test runs: BRUNNER_SKIP_FILMS=1 skips the front end's films.
        if (const char* skip = std::getenv("BRUNNER_SKIP_FILMS"); skip && std::string_view(skip) == "1")
        {
            brunner::frontend::skipFilms(hooks);
        }
        // For comparing: BRUNNER_CONSOLE_TIMING=1 keeps the console's 30 frames a second.
        const char* consoleTiming = std::getenv("BRUNNER_CONSOLE_TIMING");
        const auto fixes = brunner::runtime::fixes::GameFixes::install(hooks, recompiler, consoleTiming && std::string_view(consoleTiming) == "1");
        // For measuring: BRUNNER_UNCAPPED=1 lets the title's frames go without waiting for
        // the display, at whatever rate it reaches.
        const char* uncapped = std::getenv("BRUNNER_UNCAPPED");
        const bool paced = !uncapped || std::string_view(uncapped) != "1";
        // With the game's clock following the frames' time, frames wait for the display
        // rather than for the console's presentation interval.
        const bool consoleIntervals = paced && !fixes.FrameTime;
        brunner::logLine("timing: {}", fixes.FrameTime ? "the game's clock follows the frames, which the display paces" : "the console's frame rate");
        // Twice the console's 640x480 to start with; the image scales to the window.
        const auto window = brunner::platform::Window::create("bRunner", { 1280, 960 });
        // The NV2A layer and the renderer's backend work apart from the title, each on a
        // thread of its own where the processor has the threads for it, or else sharing
        // one. BRUNNER_GPU_THREADS=2, 1 or 0 chooses, 0 working on the title's threads.
        const std::uint32_t gpuThreads = graphicsThreads();
        brunner::logLine("graphics: {}", gpuThreads == 2 ? "the NV2A layer and the renderer on threads of their own" : gpuThreads == 1 ? "the NV2A layer and the renderer on one thread"
                                                                                                                                       : "the NV2A layer and the renderer on the title's threads");
        const auto renderer = brunner::render::createRenderer(window.get(), paced, gpuThreads == 2);
        brunner::nv2a::GPU gpu(*renderer, brunner::platform::cacheDirectory());
        // Declared before the Direct3D replacement, so that the title stops before the
        // layer's last work is done.
        brunner::nv2a::GPUThread gpuThread(gpu, gpuThreads >= 1);
        // The output opens first: the console's audio setting reports its speakers.
        brunner::apu::Mixer mixer;
        const auto audio = brunner::platform::AudioOutput::open(mixer);
        mixer.setSurround(audio->channels() >= brunner::apu::SpeakerCount);
        // Opened on the main thread, whose event loop keeps the controllers current.
        const auto gamepads = brunner::platform::Gamepads::open();
        bkrnl::KernelOptions options;
        options.Speakers = mixer.surround() ? bkrnl::SpeakerLayout::Surround : bkrnl::SpeakerLayout::Stereo;
        options.DiscRoot = std::filesystem::absolute(xbe).parent_path();
        options.StorageRoot = std::move(storageRoot);
        options.Log = diagnostics.kernelSink();
        options.LogCategories = diagnostics.kernelCategories();
        auto kernel = bkrnl::Kernel::attach(recompiler, std::move(options));
        if (!kernel)
        {
            std::println(stderr, "bRunner: {}", kernel.error().Message);
            return EXIT_FAILURE;
        }
        // Once the kernel has laid out the console's memory. BRUNNER_WRITE_TRACKING=0
        // leaves it untracked, so that textures are checked by their contents and vertices
        // streamed, as hosts without tracking do.
        if (const char* tracking = std::getenv("BRUNNER_WRITE_TRACKING"); !tracking || std::string_view(tracking) != "0")
        {
            gpu.watchWrites(recompiler);
        }
        // Declared after the kernel, so that it stops the title before the kernel goes.
        brunner::d3d::Direct3D direct3D(recompiler, *kernel, gpuThread, consoleIntervals);
        brunner::dsound::DirectSound directSound(recompiler, *kernel, mixer);
        brunner::xinput::XInput xinput(recompiler, *kernel, gamepads.get());
        if (auto started = kernel->start(); !started)
        {
            std::println(stderr, "bRunner: {}", started.error().Message);
            return EXIT_FAILURE;
        }
        // The title runs on threads of its own; the main thread serves the window until the
        // title stops or the user closes it.
        std::optional<bjit::Result<bjit::StopInfo>> stop;
        if (window)
        {
            std::thread waiter([&]
            {
                stop = recompiler.waitForStop();
                window->stop();
            });
            if (window->run())
            {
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
