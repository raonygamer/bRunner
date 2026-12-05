#pragma once

#include <bjit/Memory.hpp>
#include <bjit/Recompiler.hpp>

#include <safetyhook/mid_hook.hpp>

#include <cstdint>
#include <mutex>
#include <optional>
#include <string_view>
#include <vector>

namespace brunner::hooks
{
    // Mid-function hooks in the title's code. A hook runs at a title instruction, before it,
    // with the title's registers in the context's: EAX to EDI in the low halves of RAX to
    // RDI, ESP in RSP and EFLAGS in RFLAGS, which it may read and change. The instruction is
    // found by its bytes, and hooked in each of bJIT's translations of it as bJIT makes them.
    //
    // A hook runs on the title's stack, with the title's floating-point modes: keep it short,
    // and leave calls into title code to bound functions.
    class MidHooks
    {
    public:
        // Hooks placed after title code ran are not seen by threads already in it, so place
        // them before the title starts.
        explicit MidHooks(bjit::Recompiler& recompiler);
        // Removes the hooks; the title must have stopped.
        ~MidHooks();
        MidHooks(const MidHooks&) = delete;
        MidHooks& operator=(const MidHooks&) = delete;

        // The address offset bytes into the one match of signature, in libhat's notation,
        // in the image's section; empty, and logged, when there is no match or more than one.
        std::optional<bjit::Address> find(std::string_view section, std::string_view signature, std::int32_t offset = 0) const;

        // Whether the image's loaded code at address is signature, in libhat's notation.
        bool matches(bjit::Address address, std::string_view signature) const;

        // Runs function at the instruction at address.
        void hook(bjit::Address address, safetyhook::MidHookFn function);

    private:
        bjit::Recompiler& m_Recompiler;
        std::mutex m_Mutex;
        std::vector<safetyhook::MidHook> m_Hooks;
    };
}
