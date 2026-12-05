#include "runtime/fixes/Weapons.hpp"

#include "game/CodeSearch.hpp"
#include "runtime/fixes/CodeSite.hpp"
#include "runtime/fixes/FrameClock.hpp"
#include "runtime/fixes/WeaponLayout.hpp"

#include <bjit/Recompiler.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <string_view>
#include <utility>

namespace brunner::runtime::fixes
{
    namespace
    {
        // A weapon's fire update, stdcall with 8 arguments, the weapon the first:
        // push ecx; push ebx; push ebp; mov ebp, [esp+0x10]. Its returns, ret 0x20, which
        // show it is the function the hook expects.
        constexpr CodeSite s_FireUpdate{ 0x001EEFD0, "51 53 55 8B 6C 24 10 8A D8 8B 85 F0" };
        constexpr std::array<CodeSite, 5> s_FireReturns{ {
            { 0x001EF142, "C2 20 00 C7 07 0A 00 00 00 C7 47 0C" },
            { 0x001EF687, "C2 20 00 8B 8F 98 00 00 00 89 48 14" },
            { 0x001EF6DB, "C2 20 00 89 58 14 84 D2 74 35 8B 85" },
            { 0x001EFE1C, "C2 20 00 66 83 78 18 00 0F 8E D4 00" },
            { 0x001F014C, "C2 20 00 90" },
        } };
        // A player's animation update, stdcall with the controller as its one argument:
        // sub esp, 8; push ebp; mov ebp, [esp+0x10]. Its returns, ret 4, likewise.
        constexpr CodeSite s_AnimationUpdate{ 0x0017B130, "83 EC 08 55 8B 6C 24 10 33 C0 8B CD" };
        constexpr std::array<CodeSite, 3> s_AnimateReturns{ {
            { 0x0017B2BC, "C2 04 00 8B F0 BF ? ? ? ? B9 04" },
            { 0x0017B2EB, "C2 04 00 6A 06 68 ? ? ? ? 53 E8" },
            { 0x0017B3B1, "C2 04 00 CC CC CC CC" },
        } };
        // A weapon sound that holds for the seconds in its second stack argument:
        // push ebp; mov ebp, esp; mov ecx, [eax+0x58].
        constexpr CodeSite s_HoldSound{ 0x0013FC20, "55 8B EC 8B 48 58 83 E4 F0 85 C9 74" };
        // The zoom's update, the weapon in ECX and the next magnification in XMM0:
        // mov eax, [0x2D12B8]; mov dl, [eax+0x16A4].
        constexpr CodeSite s_Zoom{ 0x001BB2BA, "A1 ? ? ? ? 8A 90 A4 16 00 00 84" };
        // The recoil's share kept each step in XMM0: mulss xmm0, [ebx+0x4C4].
        constexpr CodeSite s_Recoil{ 0x001E5FB7, "F3 0F 59 83 C4 04 00 00 8B 83 24 03" };
        // The sway's update, the weapon's motion in EAX: movss xmm1, [eax+0xF4]; and its end.
        constexpr CodeSite s_BeginSway{ 0x001E6392, "F3 0F 10 88 F4 00 00 00 F3 0F 10 80" };
        constexpr CodeSite s_EndSway{ 0x001E644A, "89 44 24 1C C7 44 24 14 00 00 00 80" };

        // The weapon's firing animations, which may start while it is ready to fire.
        constexpr std::array<std::string_view, 6> s_ShotAnimations{ "S_100", "S_110", "S_114", "S_130", "S_170", "S_176" };
        // A firing loop's animation.
        constexpr std::uint32_t s_LoopAnimation = 3;

        struct Fire
        {
            layout::WeaponInstance* Weapon = nullptr;
            float Wait = 0.f;
            float Delta = 0.f;
        };

        struct Animation
        {
            layout::AnimationController* Controller = nullptr;
            layout::AnimationClip* Clip = nullptr;
            layout::AnimationClip* Previous = nullptr;
            std::int16_t Slot = 0;
        };

        struct Sway
        {
            layout::WeaponMotion* Motion = nullptr;
            std::array<float, 2> Gains{};
        };

        thread_local Sway s_Sway;
        // Whether the local player's weapon went back to idle within a console step of a
        // shot, which then may not fire again before its wait is over.
        std::atomic<bool> s_IdleEarly = false;

        bool local(const layout::Player* player)
        {
            const layout::World* world = layout::World::get();
            return world && player && player == &world->Local;
        }

        template <typename T>
        T* argument(const bjit::CallFrame& frame)
        {
            const bjit::Address address = frame.argument(0);
            return address ? bjit::toPointer<T>(address) : nullptr;
        }

        Fire startFire(const bjit::CallFrame& frame)
        {
            auto* weapon = argument<layout::WeaponInstance>(frame);
            const layout::World* world = layout::World::get();
            return weapon && world ? Fire{ weapon, weapon->Wait, world->Timer.Delta } : Fire{};
        }

        void finishFire(const Fire& fire)
        {
            layout::WeaponInstance* weapon = fire.Weapon;
            if (!weapon)
            {
                return;
            }
            if (layout::Player* owner = weapon->Owner.get(); weapon->Owner && local(owner))
            {
                if (weapon->State != 1 || weapon->Wait != fire.Wait)
                {
                    s_IdleEarly.store(false, std::memory_order_relaxed);
                }
                else if (s_IdleEarly.load(std::memory_order_relaxed))
                {
                    owner->FireRequest = 0;
                }
            }
            if (weapon->Wait != fire.Wait)
            {
                const float rest = fire.Wait <= 0.f && fire.Wait > -fire.Delta ? fire.Wait : -fire.Delta;
                weapon->Wait = FrameClock::wholeFrames(weapon->Wait, rest);
            }
        }

        bool isShot(const char (&name)[13])
        {
            const std::string_view clip(name, std::find(name, name + sizeof(name), '\0'));
            return std::ranges::any_of(s_ShotAnimations, [clip](std::string_view suffix)
            {
                return clip.ends_with(suffix);
            });
        }

        Animation startAnimation(const bjit::CallFrame& frame)
        {
            auto* controller = argument<layout::AnimationController>(frame);
            if (controller && controller->Owner && local(controller->Owner.get()) && controller->Clip)
            {
                return { controller, controller->Clip.get(), controller->Previous ? controller->Previous.get() : nullptr, controller->Clip->FadeSlot };
            }
            return {};
        }

        // A new animation started within a console step: an idle one holds the trigger
        // until the weapon may fire again, and the firing loop it replaces fades out.
        void finishAnimation(const Animation& animation)
        {
            if (!animation.Controller || animation.Clip->FadeSlot == animation.Slot || FrameClock::share() >= 1.f)
            {
                return;
            }
            const layout::WeaponInstance* weapon = animation.Controller->Owner->Weapon ? animation.Controller->Owner->Weapon.get() : nullptr;
            if (weapon && weapon->State == 1 && !isShot(animation.Controller->Name))
            {
                s_IdleEarly.store(true, std::memory_order_relaxed);
            }
            const layout::AnimationClip* previous = animation.Previous;
            if (previous && previous->Type == s_LoopAnimation && previous->Hash == layout::AnimationClip::FireLoop && animation.Slot >= 0 &&
                static_cast<std::size_t>(animation.Slot) < animation.Clip->Fades.size() && animation.Clip->Fades[animation.Slot].Active)
            {
                animation.Clip->Fades[animation.Slot].Mode = 2;
            }
        }

        void holdSound(bjit::InstructionContext& context)
        {
            const layout::World* world = layout::World::get();
            if (!world)
            {
                return;
            }
            auto* duration = bjit::toPointer<float>(context.registerValue(bjit::Register::ESP) + 8);
            *duration = FrameClock::wholeFrames(*duration, world->Timer.Delta);
        }

        void zoom(bjit::InstructionContext& context)
        {
            const auto* weapon = bjit::toPointer<const layout::WeaponInstance>(context.registerValue(bjit::Register::ECX));
            const layout::Player* owner = weapon->Owner ? weapon->Owner.get() : nullptr;
            const float old = owner ? owner->Zoom : 0.f;
            float& next = context.xmm(0).F32[0];
            if (!(old > 0.f) || next == old)
            {
                return;
            }
            const float share = FrameClock::share();
            next = !weapon->Aiming && old > 1.f ? 1.f + (old - 1.f) * std::pow((next - 1.f) / (old - 1.f), share) : old * std::pow(next / old, share);
        }

        void recoil(bjit::InstructionContext& context)
        {
            float& kept = context.xmm(0).F32[0];
            kept = std::pow(kept, FrameClock::share());
        }

        void beginSway(bjit::InstructionContext& context)
        {
            auto* motion = bjit::toPointer<layout::WeaponMotion>(context.registerValue(bjit::Register::EAX));
            s_Sway = { motion, motion->Sway };
            const float share = FrameClock::share();
            for (float& gain : motion->Sway)
            {
                gain = 1.f - std::pow(1.f - gain, share);
            }
        }

        void endSway(bjit::InstructionContext&)
        {
            if (const Sway sway = std::exchange(s_Sway, {}); sway.Motion)
            {
                sway.Motion->Sway = sway.Gains;
            }
        }

        // A reload's blur, set in the player's animation update with the clip in ECX and
        // its frames times the game's step in XMM0: movss xmm1, [0x295C6C]; xorps xmm2, xmm2.
        constexpr CodeSite s_ReloadBlur{ 0x0017B31C, "F3 0F 10 0D ? ? ? ? 0F 57 D2 F3 0F 59 C1" };

        // The blur holds for the clip's frames at the console's frame rate, not this frame's.
        void holdReloadBlur(bjit::InstructionContext& context)
        {
            const auto* clip = bjit::toPointer<const layout::AnimationClip>(context.registerValue(bjit::Register::ECX));
            context.xmm(0).F32[0] = clip->Frames * FrameClock::retailSeconds();
        }
    }

    void timeWeaponsInFrameTime(bjit::Recompiler& recompiler)
    {
        constexpr std::array sites{ s_FireUpdate, s_FireReturns[0], s_FireReturns[1], s_FireReturns[2], s_FireReturns[3], s_FireReturns[4], s_AnimationUpdate, s_AnimateReturns[0], s_AnimateReturns[1], s_AnimateReturns[2], s_HoldSound, s_Zoom, s_Recoil, s_BeginSway, s_EndSway, s_ReloadBlur };
        if (!present(game::CodeSearch(recompiler), "weapons' timing", sites))
        {
            return;
        }
        bjit::HookManager& hooks = recompiler.hookManager();
        hooks.hookFunction(s_FireUpdate.Address, [](bjit::CallFrame& frame)
        {
            const Fire fire = startFire(frame);
            frame.callOriginal();
            if (!frame.ended())
            {
                finishFire(fire);
            }
        }, bjit::CallingConvention::Stdcall, 8);
        hooks.hookFunction(s_AnimationUpdate.Address, [](bjit::CallFrame& frame)
        {
            const Animation animation = startAnimation(frame);
            frame.callOriginal();
            if (!frame.ended())
            {
                finishAnimation(animation);
            }
        }, bjit::CallingConvention::Stdcall, 1);
        hooks.hookInstruction(s_HoldSound.Address, &holdSound);
        hooks.hookInstruction(s_Zoom.Address, &zoom);
        hooks.hookInstruction(s_Recoil.Address, &recoil);
        hooks.hookInstruction(s_BeginSway.Address, &beginSway);
        hooks.hookInstruction(s_EndSway.Address, &endSway);
        hooks.hookInstruction(s_ReloadBlur.Address, &holdReloadBlur);
    }

    namespace
    {
        // The player's movement, its speed per step in XMM1: comiss xmm1, xmm0.
        constexpr CodeSite s_Movement{ 0x001CC672, "0F 2F C8 0F 57 D2 76 10 8D 4C 24 1C" };

        void move(bjit::InstructionContext& context)
        {
            context.xmm(1).F32[0] *= FrameClock::share();
        }
    }

    void movePlayerInFrameTime(bjit::Recompiler& recompiler)
    {
        constexpr std::array sites{ s_Movement };
        if (present(game::CodeSearch(recompiler), "the player's movement", sites))
        {
            recompiler.hookManager().hookInstruction(s_Movement.Address, &move);
        }
    }
}
