#include "runtime/fixes/Physics.hpp"

#include "game/CodeSearch.hpp"
#include "runtime/fixes/CodeSite.hpp"
#include "runtime/fixes/FrameClock.hpp"
#include "runtime/fixes/PhysicsLayout.hpp"

#include <bjit/Recompiler.hpp>

#include <array>
#include <cmath>
#include <cstdint>
#include <initializer_list>

namespace brunner::runtime::fixes
{
    namespace
    {
        // The dynamics' step, with the world's update about to run: mov ecx, [edi+0x354].
        constexpr CodeSite s_UpdateWorld{ 0x001F11CD, "8B 8F 54 03 00 00 8B 11 8D 77 30 FF" };
        // A body's damping, its linear and angular gains in XMM0 and XMM1:
        // movss [esp+0xC], xmm1.
        constexpr CodeSite s_BodyDamping{ 0x00077D9B, "F3 0F 11 4C 24 0C 8D 54 24 0C F3 0F" };
        // The body's linear and angular speed limits, each in XMM1 before it is squared:
        // mulss xmm1, xmm1.
        constexpr CodeSite s_LinearLimit{ 0x00077DFF, "F3 0F 59 C9 0F 2F C1 0F 28 E0 76 37" };
        constexpr CodeSite s_AngularLimit{ 0x00077E74, "F3 0F 59 C9 0F 2F C1 0F 28 E8 76 37" };
        // The body's count toward rest, under the rest limit: inc dword [esi+0xAC].
        constexpr CodeSite s_CountRest{ 0x00077EE9, "FF 86 AC 00 00 00 8B 80 8C 03 00 00" };
        // A joint's correction of the gap between its bodies, the gap in XMM1 and the
        // bodies' motion in XMM2: movaps xmm3, [esp+0x1F8].
        constexpr CodeSite s_JointGap{ 0x00078B0F, "0F 28 9C 24 F8 01 00 00 0F 28 C1 0F" };
        // A joint's limits on the stack, low at ESP+0x60 and high at ESP+0x80, before it
        // returns its bodies within them: movaps xmm0, [ebx+0xA0].
        constexpr CodeSite s_JointReturn{ 0x00079327, "0F 28 83 A0 00 00 00 8B 4C 24 2C 0F" };
        // The first and later axes' low and high corrections, in XMM0 and XMM6, as they
        // are stored: movss [esp+0x70], and [esp+0x74].
        constexpr CodeSite s_FirstLow{ 0x0007941E, "F3 0F 11 44 24 70 F3 0F 10 46 24 F3" };
        constexpr CodeSite s_FirstHigh{ 0x00079429, "F3 0F 11 44 24 74 F3 0F 11 44 24 78" };
        constexpr CodeSite s_NextLow{ 0x00079464, "F3 0F 11 74 24 70 F3 0F 10 76 24 F3" };
        constexpr CodeSite s_NextHigh{ 0x0007946F, "F3 0F 11 74 24 74 F3 0F 11 74 24 78" };
        // A contact's reach, the steps a second in XMM1: lea edx, [esp+0x20].
        constexpr CodeSite s_ContactReach{ 0x000A18A5, "8D 54 24 20 F3 0F 11 02 8D 88 60 03" };
        // A moving body's look ahead, in steps in XMM0: comiss xmm0, [constant], and
        // lea edx, [esp+0x40] for the next.
        constexpr CodeSite s_FirstLookAhead{ 0x000E054A, "0F 2F 05 ? ? ? ? 0F C6 D2 24 0F" };
        constexpr CodeSite s_NextLookAhead{ 0x000E056D, "8D 54 24 40 52 6A 01 6A 00 F3 0F 11" };

        // The world's rest limit as the game set it, and whether this step counts toward
        // rest at the console's rate.
        struct RestCount
        {
            layout::PhysicsWorld* World = nullptr;
            float Limit = 0.f;
            float Written = 0.f;
            FrameCounter Steps;
            bool Counts = true;
        };

        RestCount s_Rest;

        void stepWorld(bjit::InstructionContext&)
        {
            const layout::PhysicsSystem* system = layout::PhysicsSystem::get();
            layout::PhysicsWorld* world = system && system->Active ? system->Active->World.get() : nullptr;
            const float dt = FrameClock::seconds();
            if (!world || !(dt > 0.f))
            {
                return;
            }
            world->rescale(dt);
            if (world != s_Rest.World)
            {
                s_Rest = RestCount{ .World = world, .Limit = world->RestLimit, .Written = 0.f, .Steps = {}, .Counts = true };
            }
            else if (world->RestLimit != s_Rest.Written)
            {
                s_Rest.Limit = world->RestLimit;
            }
            // The limit is on motion per step, squared.
            const float share = FrameClock::share();
            world->RestLimit = s_Rest.Written = s_Rest.Limit * share * share;
            s_Rest.Counts = s_Rest.Steps.advance();
        }

        // Between console steps, the count stays where it was. The flags the increment
        // leaves are set again before they are read.
        void countRest(bjit::InstructionContext& context)
        {
            if (!s_Rest.Counts)
            {
                context.skip();
            }
        }

        void damp(bjit::InstructionContext& context)
        {
            const float share = FrameClock::share();
            for (std::uint32_t xmm : { 0u, 1u })
            {
                float& gain = context.xmm(xmm).F32[0];
                if (gain > 0.f)
                {
                    gain = std::pow(gain, share);
                }
            }
        }

        template <std::uint32_t XMM>
        void scale(bjit::InstructionContext& context)
        {
            context.xmm(XMM).F32[0] *= FrameClock::share();
        }

        void closeGap(bjit::InstructionContext& context)
        {
            const float share = FrameClock::share();
            for (int i = 0; i < 4; i++)
            {
                const float motion = context.xmm(2).F32[i];
                float& gap = context.xmm(1).F32[i];
                gap = motion + (gap - motion) * share;
            }
        }

        void returnWithinLimits(bjit::InstructionContext& context)
        {
            const bjit::Address stack = context.registerValue(bjit::Register::ESP);
            auto* low = bjit::toPointer<layout::Vector3>(stack + 0x60);
            auto* high = bjit::toPointer<layout::Vector3>(stack + 0x80);
            const float share = FrameClock::share();
            for (std::size_t axis = 0; axis < low->size(); axis++)
            {
                const bool locked = (*low)[axis] == (*high)[axis];
                if (locked || (*high)[axis] < 0.f)
                {
                    (*high)[axis] *= share;
                }
                if (locked || (*low)[axis] > 0.f)
                {
                    (*low)[axis] *= share;
                }
            }
        }

        void reachInConsoleSteps(bjit::InstructionContext& context)
        {
            context.xmm(1).F32[0] = 1.f / FrameClock::retailSeconds();
        }

        void lookAhead(bjit::InstructionContext& context)
        {
            if (const float share = FrameClock::share(); share > 0.f)
            {
                context.xmm(0).F32[0] /= share;
            }
        }
    }

    void stepPhysicsInFrameTime(bjit::Recompiler& recompiler)
    {
        constexpr std::array sites{ s_UpdateWorld, s_BodyDamping, s_LinearLimit, s_AngularLimit, s_CountRest, s_JointGap, s_JointReturn, s_FirstLow, s_FirstHigh, s_NextLow, s_NextHigh, s_ContactReach, s_FirstLookAhead, s_NextLookAhead };
        if (!present(game::CodeSearch(recompiler), "the dynamics' step", sites))
        {
            return;
        }
        bjit::HookManager& hooks = recompiler.hookManager();
        hooks.hookInstruction(s_UpdateWorld.Address, &stepWorld);
        hooks.hookInstruction(s_BodyDamping.Address, &damp);
        hooks.hookInstruction(s_LinearLimit.Address, &scale<1>);
        hooks.hookInstruction(s_AngularLimit.Address, &scale<1>);
        hooks.hookInstruction(s_CountRest.Address, &countRest);
        hooks.hookInstruction(s_JointGap.Address, &closeGap);
        hooks.hookInstruction(s_JointReturn.Address, &returnWithinLimits);
        hooks.hookInstruction(s_FirstLow.Address, &scale<0>);
        hooks.hookInstruction(s_FirstHigh.Address, &scale<0>);
        hooks.hookInstruction(s_NextLow.Address, &scale<6>);
        hooks.hookInstruction(s_NextHigh.Address, &scale<6>);
        hooks.hookInstruction(s_ContactReach.Address, &reachInConsoleSteps);
        hooks.hookInstruction(s_FirstLookAhead.Address, &lookAhead);
        hooks.hookInstruction(s_NextLookAhead.Address, &lookAhead);
    }

    namespace
    {
        // The update of all shards and debris: push ebp; mov ebp, esp; and esp, -16.
        constexpr CodeSite s_UpdateDebris{ 0x001690D0, "55 8B EC 83 E4 F0 81 EC B4 00 00 00" };
        // A shard's lifetime and its delay, counted in steps: dec word [ebx+0x10A], and
        // dec eax for the delay at [ebx+0x108].
        constexpr CodeSite s_ShardLifetime{ 0x00169160, "66 FF 8B 0A 01 00 00 66 83 BB 0A 01" };
        constexpr CodeSite s_ShardDelay{ 0x001691CF, "48 8B FB 81 C6 64 11 01 00 66 89 83" };
        // Its spin per step in XMM1, before the spin's change is added: addss xmm1,
        // [ebx+0xF8].
        constexpr CodeSite s_ShardSpin{ 0x00169368, "F3 0F 58 8B F8 00 00 00 F3 0F 10 83" };
        // Its angle turned by the spin in XMM1, as it is stored: movss [ebx+0xF4], xmm0.
        constexpr CodeSite s_ShardTurn{ 0x001693A2, "F3 0F 11 83 F4 00 00 00 89 54 24 4C" };
        // Its velocity's and its position's change per step in XMM0, as they are added:
        // addps xmm1, xmm0.
        constexpr CodeSite s_ShardVelocity{ 0x001693ED, "0F 58 C8 0F 29 08 0F 28 00 0F 28 4C" };
        constexpr CodeSite s_ShardPosition{ 0x001693FB, "0F 58 C8 83 C4 04 0F 29 0A 81 C6 64" };

        // The shard's angle, which the turn adds to.
        constexpr std::uint32_t s_ShardAngle = 0xF4;

        FrameCounter s_DebrisSteps;
        bool s_DebrisCounts = true;

        void updateDebris(bjit::InstructionContext&)
        {
            s_DebrisCounts = s_DebrisSteps.advance();
        }

        // Between console steps, the counts stay where they were. The flags the decrements
        // leave are set again before they are read.
        void holdCount(bjit::InstructionContext& context)
        {
            if (!s_DebrisCounts)
            {
                context.skip();
            }
        }

        void turn(bjit::InstructionContext& context)
        {
            const float angle = bjit::load<float>(context.registerValue(bjit::Register::EBX) + s_ShardAngle);
            context.xmm(0).F32[0] = angle + context.xmm(1).F32[0] * FrameClock::share();
        }

        void move(bjit::InstructionContext& context)
        {
            const float share = FrameClock::share();
            for (float& lane : context.xmm(0).F32)
            {
                lane *= share;
            }
        }
    }

    void stepDebrisInFrameTime(bjit::Recompiler& recompiler)
    {
        constexpr std::array sites{ s_UpdateDebris, s_ShardLifetime, s_ShardDelay, s_ShardSpin, s_ShardTurn, s_ShardVelocity, s_ShardPosition };
        if (!present(game::CodeSearch(recompiler), "debris' step", sites))
        {
            return;
        }
        bjit::HookManager& hooks = recompiler.hookManager();
        hooks.hookInstruction(s_UpdateDebris.Address, &updateDebris);
        hooks.hookInstruction(s_ShardLifetime.Address, &holdCount);
        hooks.hookInstruction(s_ShardDelay.Address, &holdCount);
        hooks.hookInstruction(s_ShardSpin.Address, &scale<1>);
        hooks.hookInstruction(s_ShardTurn.Address, &turn);
        hooks.hookInstruction(s_ShardVelocity.Address, &move);
        hooks.hookInstruction(s_ShardPosition.Address, &move);
    }
}
