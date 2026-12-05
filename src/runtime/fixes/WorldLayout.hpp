#pragma once

#include "game/Revision.hpp"

#include <bjit/Memory.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>

// BLACK's world and its clock (USA default.xbe), as far as the fixes use them.
namespace brunner::runtime::fixes::layout
{
    using bjit::Address;

    struct WeaponInstance;

    // The game's clock, which counts the game's steps in the frames shown. Its update at
    // 0xBE3F0 takes the clock in ECX: it adds the frames since the last update at Frame
    // to the steps, and sets Time from them in steps of RetailStep (0xBE45B to 0xBE485).
    struct GameTimer
    {
        // The frames shown, which the update compares with the last it saw (0xBE3F3).
        static constexpr game::Address Frame{ 0x002F4368 };
        // The seconds of a step at the console's frame rate: a thirtieth.
        static constexpr game::Address RetailStep{ 0x002F3A38 };

        std::uint32_t LastFrame;
        std::byte Unknown4[0xC - 0x4];
        std::uint32_t WholeSteps;
        std::uint32_t PartialSteps;
        std::byte Unknown14[0x18 - 0x14];
        // The steps a frame is divided in (0xBE427).
        std::uint32_t Divisor;
        // The seconds of a step, which the game's simulation advances by.
        float Delta;
        float Time;

        double steps() const
        {
            return WholeSteps + static_cast<double>(PartialSteps) / std::max(Divisor, 1u);
        }
    };

    static_assert(offsetof(GameTimer, WholeSteps) == 0xC && offsetof(GameTimer, Divisor) == 0x18);
    static_assert(offsetof(GameTimer, Delta) == 0x1C && offsetof(GameTimer, Time) == 0x20);

    struct Player
    {
        std::byte Unknown0[0x29C];
        bjit::Pointer32<WeaponInstance> Weapon;
        std::byte Unknown2A0[0x2A4 - 0x2A0];
        // The view's magnification, which the zoom's update at 0x1BB2BA steps toward the
        // weapon's.
        float Zoom;
        std::byte Unknown2A8[0x32C - 0x2A8];
        // Set while the player asks to fire.
        std::uint32_t FireRequest;
    };

    static_assert(offsetof(Player, Weapon) == 0x29C && offsetof(Player, Zoom) == 0x2A4 && offsetof(Player, FireRequest) == 0x32C);

    // The world of the level being played, which starts with its clock.
    struct World
    {
        // Read as the world by the loader's wait at 0x1F9130.
        static constexpr game::Address Current{ 0x002D45D4 };

        GameTimer Timer;
        std::byte Unknown24[0x30 - sizeof(GameTimer)];
        Player Local;

        static World* get()
        {
            const Address world = bjit::load<Address>(Current);
            return world ? bjit::toPointer<World>(world) : nullptr;
        }
    };

    static_assert(sizeof(GameTimer) == 0x24 && offsetof(World, Local) == 0x30);

    // The game, which keeps the clock the front end's films and the player's animations
    // take their steps from (0x17B314, 0x206180).
    struct Game
    {
        static constexpr game::Address Current{ 0x002D45F0 };

        std::byte Unknown0[0x20120];
        GameTimer Timer;

        static Game* get()
        {
            const Address game = bjit::load<Address>(Current);
            return game ? bjit::toPointer<Game>(game) : nullptr;
        }
    };

    static_assert(offsetof(Game, Timer) + offsetof(GameTimer, Delta) == 0x2013C);
}
