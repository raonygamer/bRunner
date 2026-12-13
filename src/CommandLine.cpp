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
#include <string_view>
#include <thread>

namespace runner
{
    namespace
    {
        /// Reads an option's value into the command line; returns why it cannot.
        using Setter = std::function<std::optional<std::string>(CommandLine&, std::string_view)>;

        /// Associates an option's spelling and help text with its parser.
        struct Option
        {
            std::string_view Name; ///< Long option name without the leading dashes.
            /// What its value is, for the usage; empty for a switch.
            std::string_view Value;
            std::string_view Description; ///< Explanation printed beside the option.
            Setter Set;                   ///< Stores a validated value or returns a diagnostic.
        };

        /// Recognizes the accepted affirmative and negative spellings.
        ///
        /// @param value Text following the equals sign.
        /// @return The requested state or no value if unrecognized.
        std::optional<bool> ReadSwitch(std::string_view value)
        {
            constexpr std::array<std::string_view, 4> On{ "1", "on", "true", "yes" };
            constexpr std::array<std::string_view, 4> Off{ "0", "off", "false", "no" };
            if (std::ranges::find(On, value) != On.end())
            {
                return true;
            }
            if (std::ranges::find(Off, value) != Off.end())
            {
                return false;
            }
            return std::nullopt;
        }

        /// Binds an on or off option to a host flag.
        ///
        /// @param field Member to update after validation.
        /// @return A setter that rejects unknown boolean spellings.
        Setter SwitchOf(bool RunnerOptions::* field)
        {
            return [field](CommandLine& line, std::string_view value) -> std::optional<std::string>
            {
                const std::optional<bool> on = ReadSwitch(value);
                if (!on)
                {
                    return std::format("is on or off, not {}", value);
                }
                line.Options.*field = *on;
                return std::nullopt;
            };
        }

        /// Binds a path option to an absolute path.
        ///
        /// @param field Member to update after validation.
        /// @return A setter that rejects empty paths.
        Setter PathOf(std::filesystem::path RunnerOptions::* field)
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

        /// Restricts a string option to the given spellings.
        ///
        /// @param field Member to update after validation.
        /// @param choices Accepted strings, borrowed for the setter's lifetime.
        /// @return A setter that reports accepted alternatives on failure.
        Setter ChoiceOf(std::string RunnerOptions::* field, std::span<const std::string_view> choices)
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

        /// Command-line spellings for the translation optimizer.
        constexpr std::array<std::string_view, 2> MagnumModes{ "off", "translation" };
        /// Supported strategies for mapping title addresses.
        constexpr std::array<std::string_view, 3> Addressings{ "automatic", "based", "identity" };

        /// Shares one option table between parsing and help generation.
        ///
        /// @return The process-lifetime table in display order.
        const std::array<Option, 21>& GetOptions()
        {
            static const std::array<Option, 21> Options{ {
                { "game", "<disc image, folder or default.xbe>", "The game's disc: an image of it, or its files extracted. Default: game.iso beside bRunner, or else game.", PathOf(&RunnerOptions::Game) },
                { "hdd", "<folder>", "The console's hard disk. Default: storage beside bRunner.", PathOf(&RunnerOptions::HardDisk) },
                { "mods", "<folder>", "Where mods are installed, the runtime among them. Default: RUNNER_MODS_DIR where it is set, else mods beside bRunner.", PathOf(&RunnerOptions::Mods) },
                { "console-timing", "", "Keeps the console's 30 frames a second, for comparing.", SwitchOf(&RunnerOptions::ConsoleTiming) },
                { "uncapped", "", "Lets frames go without waiting for the display, for measuring; the game runs fast.", SwitchOf(&RunnerOptions::Uncapped) },
                { "debugger", "", "Enables guest instruction stops and stepping. This disables Magnum and translation rules.", SwitchOf(&RunnerOptions::Debugger) },
                { "debug-http", "<port>", "Serve local debug requests on 127.0.0.1. Requires BRUNNER_DEBUG_TOKEN (32 or more characters).", [](CommandLine& line, std::string_view value) -> std::optional<std::string>
            {
                std::uint16_t port = 0;
                const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), port);
                if (error != std::errc{} || end != value.data() + value.size() || port == 0)
                {
                    return "needs a port from 1 to 65535";
                }
                line.Options.DebugHTTP = port;
                return std::nullopt;
            } },
                { "debug-write", "", "Permit authenticated debug clients to change game state or control execution.", SwitchOf(&RunnerOptions::DebugWrite) },
                { "perf-map", "", "Writes a map of the translated code for profilers: /tmp/perf-<pid>.map on Linux, perf-<pid>.map in the app's cache folder on Android.", SwitchOf(&RunnerOptions::PerfMap) },
                { "dump-translation", "<folder>", "Writes each block bJIT translates to a folder of its own in the folder: the game's code and the host's code, linked to each other by line; and linkings.json, what links to what. Written on a thread of its own; blocks are dropped rather than wait for the disk.", PathOf(&RunnerOptions::TranslationDump) },
                { "write-tracking", "", "Tracks the game's writes to its memory, so that textures and vertices are checked only when written. On by default.", SwitchOf(&RunnerOptions::WriteTracking) },
                { "translation-rules", "", "Lets the runtime translate the game's instructions its own way where that is faster. On by default; off for comparing.", SwitchOf(&RunnerOptions::TranslationRules) },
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
                { "log", "<categories>", "More of what bJIT and bKRNL do, as a comma-separated list: jit, magnum, drops, links, hooks (instruction hooks that find the x87 in use), threads, memory, files, sections, bjit, bkrnl or all; timings, in debug builds, starts each line with the seconds since bRunner started.", [](CommandLine& line, std::string_view value) -> std::optional<std::string>
            {
                line.Options.Log = value;
                return std::nullopt;
            } },
                { "magnum", "<off or translation>", "bJIT's optimizer: off, or rewriting blocks as they are translated. Default: translation.", ChoiceOf(&RunnerOptions::Magnum, MagnumModes) },
                { "title-addressing", "<automatic, based or identity>", "Where the game's memory goes: at its own addresses where they are free, in a 4 GB block of its own, or at its own addresses only.", ChoiceOf(&RunnerOptions::TitleAddressing, Addressings) },
                { "version", "", "Prints bRunner's, bJIT's and bKRNL's versions.", [](CommandLine& line, std::string_view value) -> std::optional<std::string>
            {
                line.ShowVersion = ReadSwitch(value).value_or(true);
                return std::nullopt;
            } },
                { "help", "", "Prints this.", [](CommandLine& line, std::string_view value) -> std::optional<std::string>
            {
                line.ShowHelp = ReadSwitch(value).value_or(true);
                return std::nullopt;
            } },
            } };
            return Options;
        }
    }

    std::expected<CommandLine, std::string> CommandLine::Parse(std::span<const char* const> arguments)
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
            const auto option = std::ranges::find(GetOptions(), name, &Option::Name);
            if (option == GetOptions().end())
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
        if (line.Options.DebugWrite && !line.Options.DebugHTTP)
        {
            return std::unexpected("--debug-write requires --debug-http=<port>");
        }
        const std::filesystem::path beside = platform::GetExecutableDirectory();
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

    std::string CommandLine::GetUsage()
    {
        std::string text = "usage: brunner [--option=value ...] [game]\n\n";
        for (const Option& option : GetOptions())
        {
            const std::string spelling = option.Value.empty() ? std::format("--{}", option.Name) : std::format("--{}={}", option.Name, option.Value);
            text += std::format("  {}\n      {}\n", spelling, option.Description);
        }
        return text;
    }
}
