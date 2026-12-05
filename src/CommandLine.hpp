#pragma once

#include <brunner/RunnerContext.hpp>

#include <expected>
#include <span>
#include <string>

namespace brunner
{
    // What bRunner's command line asks for. Options are written --name=value, and a switch
    // also as --name alone, which turns it on. One argument may be bare: the game.
    struct CommandLine
    {
        RunnerOptions Options;
        bool ShowVersion = false;
        bool ShowHelp = false;

        // Reads arguments, without the program's name. Paths given are taken from the
        // current folder; those left out are game, hdd and mods beside the executable.
        static std::expected<CommandLine, std::string> parse(std::span<const char* const> arguments);

        // The options and what each does.
        static std::string usage();
    };
}
