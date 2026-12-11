#pragma once

#include <bjit/Memory.hpp>

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace bjit
{
    class Recompiler;
}

namespace bkrnl
{
    class Kernel;
}

namespace runner
{
    class Disc;
    class Input;
    class LogFeed;
    class Presentation;
    class Sound;

    namespace apu
    {
        class Mixer;
    }

    namespace d3d
    {
        class Direct3D;
    }

    namespace dsound
    {
        class DirectSound;
    }

    namespace nv2a
    {
        class GPU;
        class GPUThread;
    }

    namespace platform
    {
        class AudioOutput;
        class Gamepads;
        class Window;
    }

    namespace render
    {
        class Renderer;
    }

    namespace xinput
    {
        class XInput;
    }

    // BLACK shipped twice, in the USA and in Europe, with nearly the same executable. bRunner
    // and its modules name the game's functions and data by their addresses in the USA
    // release, which releaseAddress maps to the release being run.
    enum class Revision : std::uint32_t
    {
        USA,
        Europe,
    };

    // Where release has what the USA release has at address. The European release has the
    // same code and data, moved: the game's code by 0x30 from 0x118460, past a few front-end
    // functions it changed, and each other section with the section, by 0x20. It reorders
    // some of the game's vtables in .rdata (0x284290 to 0x285700) and changes the code of a
    // few functions (0x118390 to 0x118460, 0x11A2C0, 0x11BAF0 and the language's setup at
    // 0x1F8100); nothing named is there.
    constexpr bjit::Address releaseAddress(Revision release, bjit::Address address) noexcept
    {
        constexpr bjit::Address codeMoves = 0x00118460;
        constexpr bjit::Address codeEnd = 0x00217FAC;
        constexpr bjit::Address sectionsEnd = 0x00587A28;
        if (release == Revision::USA)
        {
            return address;
        }
        if (address >= codeMoves && address < codeEnd)
        {
            return address + 0x30;
        }
        if (address >= codeEnd && address < sectionsEnd)
        {
            return address + 0x20;
        }
        return address;
    }

    // How bRunner was asked to run, from its command line.
    struct RunnerOptions
    {
        // The game's disc: an image of it, as an .iso or .xiso; or its files extracted, as
        // their folder or its default.xbe.
        std::filesystem::path Game;
        // The console's hard disk.
        std::filesystem::path HardDisk;
        // Where mods are installed, the runtime among them.
        std::filesystem::path Mods;
        // Keeps the console's 30 frames a second and steps of a thirtieth, for comparing.
        bool ConsoleTiming = false;
        // Lets frames go without waiting for the display, for measuring.
        bool Uncapped = false;
        // Names the translated code where profilers look for it.
        bool PerfMap = false;
        // Where bJIT writes each block it translates, a folder each, and what links to what;
        // empty for nowhere.
        std::filesystem::path TranslationDump;
        // Tracks the title's writes to its memory, so that the GPU knows what changed.
        bool WriteTracking = true;
        // Lets the runtime translate the title's instructions its own way where that is
        // faster, through bJIT's translation rules; off for comparing.
        bool TranslationRules = true;
        // Interprets the title's code instead of translating it: many times slower, for
        // checking bJIT's lifter against the whole game.
        bool Interpreted = false;
        // Lowers the title's code from bJIT's bIL rather than re-encoding it, for checking
        // and measuring the lowering against the whole game.
        bool Lowered = false;
        // Runs host code with whatever the title has in the host's x87, nothing kept from
        // it: bjit::setUnsafeX87. For seeing what breaks.
        bool UnsafeX87 = false;
        // What the title's code is checked against as it runs, as "<reference>:<checked>":
        // "interpreted:lowered", or empty for nothing. Implies the checked mode.
        std::string Coherence;
        // Where blocks that differ from the reference are captured for bJIT's lowering tests;
        // empty for nowhere.
        std::filesystem::path CoherenceCapture;
        // What the title's blocks are compared with as they are translated, as
        // "<reference>:<compared>": "direct:lowered", or empty for nothing. Implies the
        // compared mode.
        std::string BlockComparison;
        // The threads the NV2A layer and the renderer work on apart from the title's, from 0
        // to 2.
        std::uint32_t GPUThreads = 2;
        // The diagnostics' categories, as a comma-separated list.
        std::string Log;
        // bJIT's optimizer: off, "translation" or "background".
        std::string Magnum;
        // Where the title's memory goes: "automatic", "based" or "identity".
        std::string TitleAddressing;
    };

    // What runs the game, handed to the runtime and, through it, to mods: one for the
    // process, which bRunner fills as it builds each part and keeps until it exits. The
    // parts are bRunner's; modules hook and call the title through Recompiler, which is
    // bJIT's, and reach the rest only through what their headers make public.
    struct Context
    {
        // Raised whenever a field is added or changes meaning; a module refuses a context
        // whose version it was not built for.
        static constexpr std::uint32_t CurrentVersion = 22;

        std::uint32_t Version = CurrentVersion;
        RunnerOptions Options;
        Revision Release = Revision::USA;
        // bRunner's version, as "0.1.0", for as long as the process runs.
        std::string_view RunnerVersion;

        bjit::Recompiler* Recompiler = nullptr;
        bkrnl::Kernel* Kernel = nullptr;
        platform::Window* Window = nullptr;
        render::Renderer* Renderer = nullptr;
        nv2a::GPU* GPU = nullptr;
        nv2a::GPUThread* GPUThread = nullptr;
        apu::Mixer* Mixer = nullptr;
        platform::AudioOutput* AudioOutput = nullptr;
        platform::Gamepads* Gamepads = nullptr;
        d3d::Direct3D* Direct3D = nullptr;
        dsound::DirectSound* DirectSound = nullptr;
        xinput::XInput* XInput = nullptr;
        // How the title is shown, which modules may change: public, in Presentation.hpp.
        runner::Presentation* Presentation = nullptr;
        // The keyboard, the mouse and the controllers as the title reads them: public, in
        // Input.hpp.
        runner::Input* Input = nullptr;
        // How the title's sound plays, which modules may change: public, in Sound.hpp.
        runner::Sound* Sound = nullptr;
        // The game's disc: public, in Disc.hpp.
        runner::Disc* Disc = nullptr;

        // Set by the runtime as it starts, when the game's clock follows the time frames
        // take rather than the console's thirtieth: frames then wait for the display
        // instead of the console's presentation interval.
        bool FrameTime = false;

        // Writes a line to bRunner's log.
        void (*Log)(std::string_view line) = nullptr;
        // The log's recent lines, bJIT's and bKRNL's among them: public, in LogFeed.hpp.
        runner::LogFeed* Logs = nullptr;

        // Where the release being run has what the USA release has at address.
        bjit::Address address(bjit::Address address) const noexcept
        {
            return releaseAddress(Release, address);
        }
    };
}
