#pragma once

#include "game/Revision.hpp"

#include <bjit/Memory.hpp>

#include <cstddef>
#include <cstdint>

// BLACK's front end and its film player (USA default.xbe), as far as bRunner uses them.
namespace brunner::frontend::layout
{
    using bjit::Address;

    // A playing film's decoder, which shows a frame each FrameLength of its clock and steps
    // the clock by ClockStep each update (0x206180). Both are the game's when the film
    // starts.
    struct FilmMovie
    {
        std::byte Unknown0[0x54];
        float FrameLength;
        float FrameTimestamp;
        float ClockStep;
    };

    static_assert(offsetof(FilmMovie, FrameLength) == 0x54 && offsetof(FilmMovie, ClockStep) == 0x5C);

    // The player of the front end's films: the logos, the attract loop, the menus'
    // backgrounds and the cinematics between missions.
    struct FilmPlayer
    {
        // The playing film's decoder, if any.
        bjit::Pointer32<FilmMovie> Movie;
        std::byte Unknown4[0x84 - 0x4];
        // The film's file name, which 0x1F3640 copies in.
        char Name[8];
        std::byte Unknown8C[0x1A8 - 0x8C];
        // From 2 to 0x1C while a film plays (0x209D40, 0x1F3600); 0x37 once it is done.
        // From 4 on, its decoder runs.
        std::uint32_t State;
        std::byte Unknown1AC[0x1B9 - 0x1AC];
        // Ends the playing film, as a press does (0x1F3688).
        std::uint8_t Skip;
    };

    static_assert(offsetof(FilmPlayer, Name) == 0x84);
    static_assert(offsetof(FilmPlayer, State) == 0x1A8);
    static_assert(offsetof(FilmPlayer, Skip) == 0x1B9);

    struct FrontEnd
    {
        std::byte Unknown0[0x4C];
        // Updated by the front end's update at 0x20F0DE, which then reads its state
        // (0x20F0E6, as FrontEnd + 0x1F4).
        FilmPlayer Films;
        std::byte Unknown206[0x20C - 0x4C - sizeof(FilmPlayer)];
        // The film playing: an index into FilmTable.
        std::uint32_t Film;
    };

    static_assert(offsetof(FrontEnd, Films) == 0x4C);
    static_assert(offsetof(FrontEnd, Films) + offsetof(FilmPlayer, State) == 0x1F4);
    static_assert(offsetof(FrontEnd, Film) == 0x20C);

    // An entry of the film table: whether the film is a menu's looping background, and the
    // format of its file name, as "LO_%s_%s" for the logos.
    struct FilmEntry
    {
        std::uint8_t Background;
        std::byte Padding1[3];
        bjit::Pointer32<const char> NameFormat;
        std::uint32_t Index;
    };

    static_assert(sizeof(FilmEntry) == 12);

    inline constexpr game::Address FilmTable{ 0x0029D9C8 };
    inline constexpr std::uint32_t FilmCount = 26;
}
