#include "CommandLine.hpp"

#include <runner/platform/Paths.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <functional>
#include <optional>
#include <ranges>
#include <string_view>
#include <thread>

namespace runner
{
    namespace
    {
        // Reads an option's value into the command line; returns why it cannot.
        using Setter = std::function<std::optional<std::string>(CommandLine&, std::string_view)>;

        struct Option
        {
            std::string_view Name;
            // What its value is, for the usage; empty for a switch.
            std::string_view Value;
            std::string_view Description;
            Setter Set;
        };

        std::optional<bool> readSwitch(std::string_view value)
        {
            constexpr std::array<std::string_view, 4> on{ "1", "on", "true", "yes" };
            constexpr std::array<std::string_view, 4> off{ "0", "off", "false", "no" };
            if (std::ranges::find(on, value) != on.end())
            {
                return true;
            }
            if (std::ranges::find(off, value) != off.end())
            {
                return false;
            }
            return std::nullopt;
        }

        Setter switchOf(bool RunnerOptions::* field)
        {
            return [field](CommandLine& line, std::string_view value) -> std::optional<std::string>
            {
                const std::optional<bool> on = readSwitch(value);
                if (!on)
                {
                    return std::format("is on or off, not {}", value);
                }
                line.Options.*field = *on;
                return std::nullopt;
            };
        }

        // Reads a comma-separated list of the names of bJIT's lowering optimizations into
        // read; returns the name that is none of them.
        std::optional<std::string> loweringOptimizationsOf(std::string_view value, bjit::LoweringOptimizations& read)
        {
            bjit::LoweringOptimizations named = 0;
            for (const auto part : std::views::split(value, ','))
            {
                const std::string_view name(part.begin(), part.end());
                const bjit::LoweringOptimizations one = bjit::loweringOptimizationNamed(name);
                if (one == 0)
                {
                    return std::format("is a list of the lowering's optimizations, and {} is none", name);
                }
                named |= one;
            }
            read = named;
            return std::nullopt;
        }

        Setter pathOf(std::filesystem::path RunnerOptions::* field)
        {
            return [field](CommandLine& line, std::string_view value) -> std::optional<std::string>
            {
                if (value.empty())
                {
                    return "needs a path";
                }
                line.Options.*field = std::filesystem::absolute(std::filesystem::path(value));
                return std::nullopt;
            };
        }

        Setter choiceOf(std::string RunnerOptions::* field, std::span<const std::string_view> choices)
        {
            return [field, choices](CommandLine& line, std::string_view value) -> std::optional<std::string>
            {
                if (std::ranges::find(choices, value) == choices.end())
                {
                    std::string known;
                    for (std::string_view choice : choices)
                    {
                        known += known.empty() ? std::string(choice) : std::format(", {}", choice);
                    }
                    return std::format("is one of {}, not {}", known, value);
                }
                line.Options.*field = value;
                return std::nullopt;
            };
        }

        constexpr std::array<std::string_view, 3> MagnumModes{ "off", "translation", "background" };
        constexpr std::array<std::string_view, 3> Addressings{ "automatic", "based", "identity" };

        const std::array<Option, 24>& options()
        {
            static const std::array<Option, 24> s_Options{ {
                { "game", "<disc image, folder or default.xbe>", "The game's disc: an image of it, or its files extracted. Default: game.iso beside bRunner, or else game.", pathOf(&RunnerOptions::Game) },
                { "hdd", "<folder>", "The console's hard disk. Default: storage beside bRunner.", pathOf(&RunnerOptions::HardDisk) },
                { "mods", "<folder>", "Where mods are installed, the runtime among them. Default: RUNNER_MODS_DIR where it is set, else mods beside bRunner.", pathOf(&RunnerOptions::Mods) },
                { "console-timing", "", "Keeps the console's 30 frames a second, for comparing.", switchOf(&RunnerOptions::ConsoleTiming) },
                { "uncapped", "", "Lets frames go without waiting for the display, for measuring; the game runs fast.", switchOf(&RunnerOptions::Uncapped) },
                { "perf-map", "", "Writes a map of the translated code for profilers: /tmp/perf-<pid>.map on Linux, perf-<pid>.map in the app's cache folder on Android.", switchOf(&RunnerOptions::PerfMap) },
                { "dump-translation", "<folder>", "Writes each block bJIT translates to a folder of its own in the folder: the game's code, its bIL before and after Magnum's passes, and the host's code, linked to each other by line; and linkings.json, what links to what. Written on a thread of its own; blocks are dropped rather than wait for the disk.", pathOf(&RunnerOptions::TranslationDump) },
                { "write-tracking", "", "Tracks the game's writes to its memory, so that textures and vertices are checked only when written. On by default.", switchOf(&RunnerOptions::WriteTracking) },
                { "translation-rules", "", "Lets the runtime translate the game's instructions its own way where that is faster. On by default; off for comparing.", switchOf(&RunnerOptions::TranslationRules) },
                { "interpreted", "", "Interprets the game's code instead of translating it: many times slower, for checking bJIT's lifter against the whole game. Translation rules do not apply.", switchOf(&RunnerOptions::Interpreted) },
                { "lowered", "", "Lowers the game's code from bJIT's IR rather than re-encoding it, for checking and measuring the lowering against the whole game.", switchOf(&RunnerOptions::Lowered) },
                { "unsafe-x87", "", "Runs host code with whatever the game has in the x87, nothing kept from it, directly translated or lowered. Unsafe: for seeing what breaks.", switchOf(&RunnerOptions::UnsafeX87) },
                { "enforce-coherence", "<interpreted:lowered>", "Runs the game's code lowered, each block checked against the interpreter as it first runs: what differs is logged and made the interpreter's. Slow. The interpreter is the only reference, as only its stores can be undone, and lowered blocks the only ones checked, as only they leave all state where it can be compared.", [](CommandLine& line, std::string_view value) -> std::optional<std::string>
            {
                if (value != "interpreted:lowered")
                {
                    return std::format("is interpreted:lowered, not {}", value);
                }
                line.Options.Coherence = value;
                line.Options.Lowered = true;
                return std::nullopt;
            } },
                { "compare-blocks", "<direct:lowered>", "Runs the game's code lowered, each block also translated directly as it is lowered, that code discarded: where the two cover other instructions or the lowered code is larger, a warning is logged, and where it is smaller, a notice, most often only tighter code. Translation is about twice as slow.", [](CommandLine& line, std::string_view value) -> std::optional<std::string>
            {
                if (value != "direct:lowered")
                {
                    return std::format("is direct:lowered, not {}", value);
                }
                line.Options.BlockComparison = value;
                line.Options.Lowered = true;
                return std::nullopt;
            } },
                { "lowering-without", "<optimizations>", "With lowered or enforce-coherence, lowers without some of the lowering's optimizations, as a comma-separated list: forms, flags, demand, schedule, homes, registers, transitions, writes, targets, kept, immediates, fused, stack, resident, inplace, status, calls, found, addresses, marks, indexed, absolute, frames, popped, transcendentals. What is left is the code each stands on, slower and as right, for telling which of them a difference comes from.", [](CommandLine& line, std::string_view value) -> std::optional<std::string>
            {
                return loweringOptimizationsOf(value, line.LoweringWithout);
            } },
                { "lowering-with", "<optimizations>", "With lowered or enforce-coherence, lowers with optimizations of the lowering that bJIT does not start with, as a comma-separated list of the names lowering-without takes. For checking and measuring one against the whole game before it is a default.", [](CommandLine& line, std::string_view value) -> std::optional<std::string>
            {
                return loweringOptimizationsOf(value, line.LoweringWith);
            } },
                { "lowering-expand-all", "", "With lowered or enforce-coherence, lowers every operation bJIT has an expansion for through it, as a host without the instructions would, for checking the expansions against the whole game. The flags an instruction leaves undefined are then clear.", [](CommandLine& line, std::string_view value) -> std::optional<std::string>
            {
                const std::optional<bool> on = readSwitch(value);
                if (!on)
                {
                    return std::format("is on or off, not {}", value);
                }
                line.LoweringExpandAll = *on;
                return std::nullopt;
            } },
                { "capture-coherence", "<folder>", "With enforce-coherence, writes each block that differs to the folder, a file each, for bJIT's lowering tests: its bIL, the state it was entered with and the memory it read or wrote. They hold the game's code and data.", pathOf(&RunnerOptions::CoherenceCapture) },
                { "gpu-threads", "<0, 1 or 2>", "Threads for the NV2A layer and the renderer apart from the game's: one each, one for both, or none. Default: 2 on processors that run six threads or more at once, else 1.", [](CommandLine& line, std::string_view value) -> std::optional<std::string>
            {
                std::uint32_t threads = 0;
                const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), threads);
                if (error != std::errc{} || end != value.data() + value.size() || threads > 2)
                {
                    return std::format("is 0, 1 or 2, not {}", value);
                }
                line.Options.GPUThreads = threads;
                return std::nullopt;
            } },
                { "log", "<categories>", "More of what bJIT and bKRNL do, as a comma-separated list: jit, magnum, drops, links, coherence, lowering, comparison, throughput, threads, memory, files, sections, bjit, bkrnl or all; timings, in debug builds, starts each line with the seconds since bRunner started.", [](CommandLine& line, std::string_view value) -> std::optional<std::string>
            {
                line.Options.Log = value;
                return std::nullopt;
            } },
                { "magnum", "<off, translation or background>", "bJIT's optimizer: off, rewriting blocks as they are translated, or the hot ones on a thread of its own. Default: translation.", choiceOf(&RunnerOptions::Magnum, MagnumModes) },
                { "title-addressing", "<automatic, based or identity>", "Where the game's memory goes: at its own addresses where they are free, in a 4 GB block of its own, or at its own addresses only.", choiceOf(&RunnerOptions::TitleAddressing, Addressings) },
                { "version", "", "Prints bRunner's, bJIT's and bKRNL's versions.", [](CommandLine& line, std::string_view value) -> std::optional<std::string>
            {
                line.ShowVersion = readSwitch(value).value_or(true);
                return std::nullopt;
            } },
                { "help", "", "Prints this.", [](CommandLine& line, std::string_view value) -> std::optional<std::string>
            {
                line.ShowHelp = readSwitch(value).value_or(true);
                return std::nullopt;
            } },
            } };
            return s_Options;
        }
    }

    std::expected<CommandLine, std::string> CommandLine::parse(std::span<const char* const> arguments)
    {
        CommandLine line;
        line.Options.Magnum = "translation";
        line.Options.TitleAddressing = "automatic";
        line.Options.GPUThreads = std::thread::hardware_concurrency() >= 6 ? 2 : 1;
        bool gameGiven = false;
        for (const char* text : arguments)
        {
            const std::string_view argument = text;
            if (!argument.starts_with("--"))
            {
                if (gameGiven)
                {
                    return std::unexpected(std::format("one game only: {} is a second", argument));
                }
                line.Options.Game = std::filesystem::absolute(std::filesystem::path(argument));
                gameGiven = true;
                continue;
            }
            const std::string_view body = argument.substr(2);
            const std::size_t equals = body.find('=');
            const std::string_view name = body.substr(0, equals);
            const auto option = std::ranges::find(options(), name, &Option::Name);
            if (option == options().end())
            {
                return std::unexpected(std::format("no option --{}", name));
            }
            if (equals == std::string_view::npos && !option->Value.empty())
            {
                return std::unexpected(std::format("--{} needs a value: --{}={}", name, name, option->Value));
            }
            const std::string_view value = equals == std::string_view::npos ? "on" : body.substr(equals + 1);
            if (const std::optional<std::string> error = option->Set(line, value))
            {
                return std::unexpected(std::format("--{} {}", name, *error));
            }
            gameGiven |= name == "game";
        }
        const std::filesystem::path beside = platform::executableDirectory();
        if (line.Options.Game.empty())
        {
            // An image takes priority over a folder beside it.
            std::error_code error;
            line.Options.Game = std::filesystem::is_regular_file(beside / "game.iso", error) ? beside / "game.iso" : beside / "game";
        }
        if (line.Options.HardDisk.empty())
        {
            line.Options.HardDisk = beside / "storage";
        }
        if (line.Options.Mods.empty())
        {
            const char* mods = std::getenv("RUNNER_MODS_DIR");
            line.Options.Mods = mods && *mods ? std::filesystem::path(mods) : beside / "mods";
        }
        return line;
    }

    std::string CommandLine::usage()
    {
        std::string text = "usage: brunner [--option=value ...] [game]\n\n";
        for (const Option& option : options())
        {
            const std::string spelling = option.Value.empty() ? std::format("--{}", option.Name) : std::format("--{}={}", option.Name, option.Value);
            text += std::format("  {}\n      {}\n", spelling, option.Description);
        }
        return text;
    }
}
