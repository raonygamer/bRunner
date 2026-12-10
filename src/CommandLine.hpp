#pragma once

#include <runner/Context.hpp>

#include <bjit/Execution.hpp>

#include <expected>
#include <span>
#include <string>

namespace runner
{
    // What bRunner's command line asks for. Options are written --name=value, and a switch
    // also as --name alone, which turns it on. One argument may be bare: the game.
    struct CommandLine
    {
        RunnerOptions Options;
        // The optimizations of bJIT's lowering to run without, for telling which of them a
        // difference comes from. bRunner's own: the runtime has no use for it.
        bjit::LoweringOptimizations LoweringWithout = 0;
        // And those to run with that bJIT does not start with, for checking one against
        // the whole game before it is a default.
        bjit::LoweringOptimizations LoweringWith = 0;
        // Whether the lowering expands every operation an expansion exists for, for
        // checking the expansions against the whole game.
        bool LoweringExpandAll = false;
        bool ShowVersion = false;
        bool ShowHelp = false;

        // Reads arguments, without the program's name. Paths given are taken from the
        // current folder; those left out are game, hdd and mods beside the executable.
        static std::expected<CommandLine, std::string> parse(std::span<const char* const> arguments);

        // The options and what each does.
        static std::string usage();
    };
}
