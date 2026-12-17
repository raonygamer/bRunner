#pragma once

#include <bjit/guest/Memory.hpp>

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

/// Execution and memory services supplied by the CPU translator.
namespace bjit::guest
{
    class Machine;
}

/// Console kernel services built on the guest machine.
namespace bkrnl
{
    class Kernel;
}

/// bRunner: what runs BLACK, the original Xbox game, on a PC, with bJIT translating its code and
/// bKRNL standing in for the console's kernel; and what it hands the runtime and mods.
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

    /// Replacements for the title's DirectSound library entry points.
    namespace dsound
    {
        class DirectSound;
    }

    /// Decoding and drawing of the title's GPU state.
    namespace nv2a
    {
        class GPU;
        class GPUThread;
    }

    /// Host window, input and audio services.
    namespace platform
    {
        class AudioOutput;
        class Gamepads;
        class Window;
    }

    /// Portable drawing operations and their backend implementations.
    namespace render
    {
        class Renderer;
    }

    /// Console controller ports and XDK input calls.
    namespace xinput
    {
        class XInput;
    }

    /// A release of BLACK.
    ///
    /// BLACK shipped twice, in the USA and in Europe, with nearly the same executable. bRunner
    /// and its modules name the game's functions and data by their addresses in the USA
    /// release, which ReleaseAddress maps to the release being run.
    enum class Revision : std::uint32_t
    {
        USA,    ///< The USA release, whose addresses bRunner and its modules name.
        Europe, ///< The European release.
    };

    /// Where a release has what the USA release has at an address.
    ///
    /// @param release The release being run.
    /// @param address An address in the USA release.
    /// @return Where @p release has the code or data at @p address; @p address itself for the
    ///         USA release, and for addresses outside the moved ranges.
    /// @note The European release has the same code and data, moved: the game's code by 0x30
    ///       from 0x118460, past a few front-end functions it changed, and each other section
    ///       with the section, by 0x20, up to 0x587A28. It reorders some of the game's vtables
    ///       in .rdata (0x284290 to 0x285700) and changes the code of a few functions
    ///       (0x118390 to 0x118460, 0x11A2C0, 0x11BAF0 and the language's setup at 0x1F8100);
    ///       nothing named is there.
    constexpr bjit::guest::Address ReleaseAddress(Revision release, bjit::guest::Address address) noexcept
    {
        constexpr bjit::guest::Address CodeMoves = 0x00118460;
        constexpr bjit::guest::Address CodeEnd = 0x00217FAC;
        constexpr bjit::guest::Address SectionsEnd = 0x00587A28;
        if (release == Revision::USA)
        {
            return address;
        }
        if (address >= CodeMoves && address < CodeEnd)
        {
            return address + 0x30;
        }
        if (address >= CodeEnd && address < SectionsEnd)
        {
            return address + 0x20;
        }
        return address;
    }

    /// How bRunner was asked to run, from its command line.
    struct RunnerOptions
    {
        /// The game's disc: an image of it, as an .iso or .xiso; or its files extracted, as
        /// their folder or its default.xbe.
        std::filesystem::path Game;
        /// The console's hard disk.
        std::filesystem::path HardDisk;
        /// Where mods are installed, the runtime among them.
        std::filesystem::path Mods;
        /// Keeps the console's 30 frames a second and steps of a thirtieth, for comparing.
        bool ConsoleTiming = false;
        /// Lets frames go without waiting for the display, for measuring.
        bool Uncapped = false;
        /// Names the translated code where profilers look for it.
        bool PerfMap = false;
        /// Emits instruction probes and makes the machine's debugger available to the runtime.
        bool Debugger = false;
        std::uint16_t DebugHTTP = 0; ///< Requested loopback port for runtime tools, zero to leave them offline.
        bool DebugWrite = false;     ///< Permit changes through authenticated local automation.
        /// Where bJIT writes each block it translates, a folder each, and what links to what;
        /// empty for nowhere.
        std::filesystem::path TranslationDump;
        /// Tracks the title's writes to its memory, so that the GPU knows what changed.
        bool WriteTracking = true;
        /// Lets the runtime translate the title's instructions its own way where that is
        /// faster, through bJIT's translation rules; off for comparing.
        bool TranslationRules = true;
        /// The threads the NV2A layer and the renderer work on apart from the title's, from 0
        /// to 2.
        std::uint32_t GPUThreads = 2;
        /// The diagnostics' categories, as a comma-separated list.
        std::string Log;
        /// bJIT's optimizer: off or "translation".
        std::string Magnum;
        /// Where the title's memory goes: "automatic", "based" or "identity".
        std::string TitleAddressing;
    };

    /// What runs the game, handed to the runtime and, through it, to mods.
    ///
    /// There is one for the process, which bRunner fills as it builds each part and keeps
    /// until it exits. The parts are bRunner's; modules hook and call the title through
    /// Machine, which is bJIT's, and reach the rest only through what their headers make
    /// public.
    ///
    /// @note A part's pointer is null until bRunner has built it; all are set by the time the
    ///       runtime starts, except Window and Gamepads, which stay null where the system has
    ///       no display or no controller support.
    struct Context
    {
        /// Raised whenever a field is added or changes meaning; a module refuses a context
        /// whose version it was not built for.
        static constexpr std::uint32_t CurrentVersion = 33;

        std::uint32_t Version = CurrentVersion; ///< The CurrentVersion bRunner was built with.
        RunnerOptions Options;                  ///< How bRunner was asked to run.
        Revision Release = Revision::USA;       ///< The release of the game being run.
        /// bRunner's release version in major.minor.patch form, valid for the process lifetime.
        std::string_view RunnerVersion;
        /// Whether bRunner is a debug build. Every build installs the runtime into the same
        /// mods folder, so a release bRunner can load the runtime a debug build left there,
        /// which runs, only slower: the runtime warns where the two differ.
        bool DebugBuild = false;

        /// bJIT's machine, which runs the title: modules hook and call it through this.
        bjit::guest::Machine* Machine = nullptr;
        bkrnl::Kernel* Kernel = nullptr;              ///< bKRNL's kernel, attached to Machine.
        platform::Window* Window = nullptr;           ///< The window the title is shown in.
        render::Renderer* Renderer = nullptr;         ///< What draws the title's frames.
        nv2a::GPU* GPU = nullptr;                     ///< The NV2A layer, over Renderer.
        nv2a::GPUThread* GPUThread = nullptr;         ///< Hands the NV2A layer its work.
        apu::Mixer* Mixer = nullptr;                  ///< The console's audio processor.
        platform::AudioOutput* AudioOutput = nullptr; ///< Where Mixer's sound plays.
        platform::Gamepads* Gamepads = nullptr;       ///< The system's game controllers.
        d3d::Direct3D* Direct3D = nullptr;            ///< What replaces the title's Direct3D.
        dsound::DirectSound* DirectSound = nullptr;   ///< What replaces its DirectSound.
        xinput::XInput* XInput = nullptr;             ///< What replaces its XInput.
        /// How the title is shown, which modules may change: public, in Presentation.hpp.
        runner::Presentation* Presentation = nullptr;
        /// The keyboard, the mouse and the controllers as the title reads them: public, in
        /// Input.hpp.
        runner::Input* Input = nullptr;
        /// How the title's sound plays, which modules may change: public, in Sound.hpp.
        runner::Sound* Sound = nullptr;
        /// The game's disc: public, in Disc.hpp.
        runner::Disc* Disc = nullptr;

        /// Set by the runtime as it starts, when the game's clock follows the time frames
        /// take rather than the console's thirtieth: frames then wait for the display
        /// instead of the console's presentation interval.
        bool FrameTime = false;

        /// Writes a line to bRunner's log.
        void (*Log)(std::string_view line) = nullptr;
        /// The log's recent lines, bJIT's and bKRNL's among them: public, in LogFeed.hpp.
        runner::LogFeed* Logs = nullptr;

        /// Where the release being run has what the USA release has at an address.
        ///
        /// @param address An address in the USA release.
        /// @return Its counterpart in Release.
        /// @see ReleaseAddress
        bjit::guest::Address Address(bjit::guest::Address address) const noexcept
        {
            return ReleaseAddress(Release, address);
        }
    };
}
