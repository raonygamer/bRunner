#include "game/FrameYield.hpp"

#include "hooks/MidHooks.hpp"

#include <thread>

namespace brunner::game
{
    namespace
    {
        // The end of the frame's pacing, where none of the states it sleeps longer in holds,
        // reached by a jump with the function's argument still on the stack: inc dword
        // [0x565620] in EAX; on the third, Sleep(1) and the count back to 0; ret 4 (0x1F9195).
        constexpr const char* s_ThirdFrameSleep = "A1 ? ? ? ? 40 83 F8 03 A3 ? ? ? ? 75 11 6A 01 E8";
    }

    void yieldWithoutSleeping(hooks::MidHooks& hooks, bjit::Recompiler& recompiler)
    {
        if (const auto address = hooks.find(".text", s_ThirdFrameSleep))
        {
            recompiler.bindFunction(*address, [](bjit::CallFrame&)
            {
                std::this_thread::yield();
            }, bjit::CallingConvention::Stdcall, 1);
        }
    }
}
