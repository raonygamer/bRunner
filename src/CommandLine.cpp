#include <runner/CommandLine.hpp>
#include <runner/Option.hpp>
#include <runner/platform/Paths.hpp>

#include <array>
#include <cstdlib>
#include <filesystem>

namespace runner
{
    namespace
    {
        using Entry = Option<CommandLine>; ///< One bootstrap option.
        using Setter = Entry::Setter;      ///< Assigns one validated bootstrap value.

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
                line.*field = std::filesystem::absolute(std::filesystem::path(value));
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
                line.*field = value;
                return std::nullopt;
            };
        }

        /// Command-line spellings for the translation optimizer.
        constexpr std::array<std::string_view, 2> MagnumModes{ "off", "translation" };
        /// Supported strategies for mapping title addresses.
        constexpr std::array<std::string_view, 3> Addressings{ "automatic", "based", "identity" };

        /// @return Options shared by parsing and help.
        std::span<const Entry> GetOptions()
        {
            static const Entry Options[] = {
                { "game", "<disc image, folder or default.xbe>", "The game's disc: an image of it, or its files extracted. Default: game.iso beside bRunner, or else game.", PathOf(&RunnerOptions::Game) },
                { "hdd", "<folder>", "The console's hard disk. Default: storage beside bRunner.", PathOf(&RunnerOptions::HardDisk) },
                { "mods", "<folder>", "Where mods are installed, the runtime among them. Default: RUNNER_MODS_DIR where it is set, else mods beside bRunner.", PathOf(&RunnerOptions::Mods) },
                { "debugger", "", "Enables guest instruction stops and stepping. This disables Magnum.", Entry::SwitchOf(&RunnerOptions::Debugger) },
                { "perf-map", "", "Writes a map of the translated code for profilers: /tmp/perf-<pid>.map on Linux, perf-<pid>.map in the app's cache folder on Android.", Entry::SwitchOf(&RunnerOptions::PerfMap) },
                { "dump-translation", "<folder>", "Writes each block bJIT translates to a folder of its own in the folder: the game's code and the host's code, linked to each other by line; and linkings.json, what links to what. Written on a thread of its own; blocks are dropped rather than wait for the disk.", PathOf(&RunnerOptions::TranslationDump) },
                { "log", "<categories>", "More of what bJIT and bKRNL do, as a comma-separated list: jit, magnum, drops, links, hooks (instruction hooks that find the x87 in use), threads, memory, files, sections, bjit, bkrnl or all; timings, in debug builds, starts each line with the seconds since bRunner started.", [](CommandLine& line, std::string_view value) -> std::optional<std::string>
            {
                line.Log = value;
                return std::nullopt;
            } },
                { "magnum", "<off or translation>", "bJIT's optimizer: off, or rewriting blocks as they are translated. Default: translation.", ChoiceOf(&RunnerOptions::Magnum, MagnumModes) },
                { "title-addressing", "<automatic, based or identity>", "Where the game's memory goes: at its own addresses where they are free, in a 4 GB block of its own, or at its own addresses only.", ChoiceOf(&RunnerOptions::TitleAddressing, Addressings) },
                { "version", "", "Prints bRunner's, bJIT's and bKRNL's versions.", Entry::SwitchOf(&CommandLine::ShowVersion) },
                { "help", "", "Prints this.", Entry::SwitchOf(&CommandLine::ShowHelp) },
            };
            return Options;
        }
    }

    std::expected<CommandLine, std::string> CommandLine::Parse(std::span<const char* const> arguments)
    {
        CommandLine line;

        for (const char* text : arguments)
        {
            const std::string_view argument = text;
            if (!argument.starts_with("--"))
            {
                if (line.GameGiven)
                {
                    return std::unexpected(std::format("one game only: {} is a second", argument));
                }
                line.Game = std::filesystem::absolute(std::filesystem::path(argument));
                line.GameGiven = true;
                continue;
            }
            auto parsed = Entry::Apply(GetOptions(), argument, line);
            if (!parsed)
                return std::unexpected(parsed.error());
            if (!*parsed)
                line.RuntimeArguments.push_back(argument);
            line.GameGiven |= argument.starts_with("--game=");
        }
        const std::filesystem::path beside = platform::GetExecutableDirectory();
        if (line.Game.empty())
        {
            // An image takes priority over a folder beside it.
            std::error_code error;
            line.Game = std::filesystem::is_regular_file(beside / "game.iso", error) ? beside / "game.iso" : beside / "game";
        }
        if (line.HardDisk.empty())
        {
            line.HardDisk = beside / "storage";
        }
        if (line.Mods.empty())
        {
            const char* mods = std::getenv("RUNNER_MODS_DIR");
            line.Mods = mods && *mods ? std::filesystem::path(mods) : beside / "mods";
        }
        return line;
    }

    std::string CommandLine::GetUsage()
    {
        return "usage: brunner [--option=value ...] [game]\n\n" + Entry::Usage(GetOptions());
    }
}
