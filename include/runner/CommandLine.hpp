#pragma once

#include <runner/Context.hpp>
#include <runner/Export.hpp>

#include <expected>
#include <span>
#include <string>
#include <vector>

namespace runner
{
    /// What bRunner's command line asks for. Options are written --name=value, and a switch also as --name alone,
    /// which turns it on. One argument may be bare: the game.
    struct RUNNER_API CommandLine : RunnerOptions
    {
        std::vector<std::string_view> RuntimeArguments; ///< Unrecognized options, validated by the runtime.
        bool ShowVersion = false;                       ///< Print build information and exit before launching the title.
        bool GameGiven = false;                         ///< Use an explicit path without prompting.
        bool ShowHelp = false;                          ///< Print usage and exit before opening the disc.

        /// Reads arguments, without the program's name. Paths given are taken from the current folder; those left
        /// out are game, hdd and mods beside the executable.
        ///
        /// @param arguments Argument tokens after the executable name.
        /// @return Parsed options or a diagnostic for the first invalid argument.
        static std::expected<CommandLine, std::string> Parse(std::span<const char* const> arguments);

        /// Builds the help shown for invalid options and explicit help requests.
        ///
        /// @return Usage text including all supported switches.
        static std::string GetUsage();
    };
}
