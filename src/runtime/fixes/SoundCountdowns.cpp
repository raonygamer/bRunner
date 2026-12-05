#include "runtime/fixes/SoundCountdowns.hpp"

#include "game/CodeSearch.hpp"
#include "runtime/fixes/CodeSite.hpp"
#include "runtime/fixes/FrameClock.hpp"

#include <bjit/Recompiler.hpp>

#include <array>
#include <atomic>

namespace brunner::runtime::fixes
{
    namespace
    {
        // The sound update (0x14B4F0), once it has serviced the mixer: xor eax, eax, to
        // count down the delays at 0x2AB27C.
        constexpr CodeSite s_CountDown{ 0x0014B4F5, "33 C0 EB 07 8D A4 24 00 00 00 00 8B" };
        // Each delay's step, the next delay in EAX: dec ecx; mov [eax+0x2AB27C], ecx.
        constexpr CodeSite s_StepDelay{ 0x0014B50A, "49 89 88 ? ? ? ? 83 C0 04 83 F8" };
        // The four byte delays after them: dec al; mov [delay], al.
        constexpr std::array<CodeSite, 4> s_StepByteDelays{ {
            { 0x0014B522, "FE C8 A2 ? ? ? ? A0 ? ? ? ? 84 C0" },
            { 0x0014B532, "FE C8 A2 ? ? ? ? A0 ? ? ? ? 84 C0" },
            { 0x0014B542, "FE C8 A2 ? ? ? ? A0 ? ? ? ? 84 C0" },
            { 0x0014B552, "FE C8 A2 ? ? ? ? C3 CC" },
        } };

        FrameCounter s_Frames;
        std::atomic<bool> s_Counting = true;

        void startCount(bjit::InstructionContext&)
        {
            s_Counting.store(s_Frames.advance(), std::memory_order_relaxed);
        }

        // Between console frames, the delays stay as they were. The flags the decrement
        // leaves are set again before they are read.
        void holdDelay(bjit::InstructionContext& context)
        {
            if (!s_Counting.load(std::memory_order_relaxed))
            {
                context.skip();
            }
        }
    }

    void countSoundsInConsoleFrames(bjit::Recompiler& recompiler)
    {
        constexpr std::array sites{ s_CountDown, s_StepDelay, s_StepByteDelays[0], s_StepByteDelays[1], s_StepByteDelays[2], s_StepByteDelays[3] };
        if (!present(game::CodeSearch(recompiler), "the sounds' delays", sites))
        {
            return;
        }
        bjit::HookManager& hooks = recompiler.hookManager();
        hooks.hookInstruction(s_CountDown.Address, &startCount);
        hooks.hookInstruction(s_StepDelay.Address, &holdDelay);
        for (const CodeSite& site : s_StepByteDelays)
        {
            hooks.hookInstruction(site.Address, &holdDelay);
        }
    }
}
