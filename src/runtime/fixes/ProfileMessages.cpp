#include "runtime/fixes/ProfileMessages.hpp"

#include "hooks/MidHooks.hpp"
#include "runtime/fixes/CodeSites.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace brunner::runtime::fixes
{
    namespace
    {
        // The profile manager, as far as its messages go (USA default.xbe).
        struct ProfileManager
        {
            // The work's state: the dispatcher at 0x1F6F60 ends it in Done or Failed.
            enum class Work : std::uint32_t
            {
                Done = 0x1F,
                Failed = 0x20,
            };

            std::byte Unknown0[0x34];
            Work State;
            std::byte Unknown38[0x504 - 0x38];
            // The seconds the message shown holds for.
            float SecondsLeft;
        };

        static_assert(offsetof(ProfileManager, State) == 0x34 && offsetof(ProfileManager, SecondsLeft) == 0x504);

        // Shows a message, the manager in ESI: xor ecx, ecx; cmp edx, ecx. Where it has set
        // the hold to 3.2 seconds, or none: mov dword [esi+0x500], -1.
        constexpr CodeSite s_ShowMessage{ 0x001F3140, "33 C9 3B D1 8D 46 3A 66 89 08 66 89" };
        constexpr CodeSite s_MessageShown{ 0x001F3178, "C7 86 00 05 00 00 FF FF FF FF C6 86" };
        // Starts the manager's work, such as a save, the manager in EDI: push esi;
        // lea esi, [edi+0x588].
        constexpr CodeSite s_StartWork{ 0x001FB560, "56 8D B7 88 05 00 00 6A 00 33 C0 8B" };
        // Whether the message's hold is over, the manager in EAX, the answer in AL; the
        // answer's end, with AL 1: pop esi; ret.
        constexpr CodeSite s_HoldExpired{ 0x001FE1D0, "56 8B F0 F3 0F 10 86 04 05 00 00 0F" };
        constexpr CodeSite s_HoldAnswered{ 0x001FE255, "5E C3 CC CC CC CC CC CC CC CC CC C6" };

        constexpr float s_HoldSeconds = 1.f;

        // The manager whose work runs, until it shows its next message.
        std::atomic<bjit::Address> s_Working = 0;
        // Whether the hold must not end yet, from its start to its answer.
        thread_local bool s_KeepHolding = false;

        void showMessage(safetyhook::Context& context)
        {
            bjit::Address manager = static_cast<bjit::Address>(context.rsi);
            s_Working.compare_exchange_strong(manager, 0);
        }

        void messageShown(safetyhook::Context& context)
        {
            auto* manager = bjit::toPointer<ProfileManager>(static_cast<bjit::Address>(context.rsi));
            if (manager->SecondsLeft > 0.f)
            {
                manager->SecondsLeft = s_HoldSeconds;
            }
        }

        void startWork(safetyhook::Context& context)
        {
            s_Working.store(static_cast<bjit::Address>(context.rdi));
        }

        void checkHold(safetyhook::Context& context)
        {
            const auto address = static_cast<bjit::Address>(context.rax);
            const auto* manager = bjit::toPointer<const ProfileManager>(address);
            s_KeepHolding = address && address == s_Working.load() && manager->SecondsLeft <= 0.f && manager->State != ProfileManager::Work::Done &&
                            manager->State != ProfileManager::Work::Failed;
        }

        void answerHold(safetyhook::Context& context)
        {
            if (std::exchange(s_KeepHolding, false))
            {
                context.rax &= ~std::uintptr_t{ 0xFF };
            }
        }
    }

    void shortenProfileMessages(hooks::MidHooks& hooks)
    {
        constexpr std::array sites{ s_ShowMessage, s_MessageShown, s_StartWork, s_HoldExpired, s_HoldAnswered };
        if (!present(hooks, "profile messages' hold", sites))
        {
            return;
        }
        hooks.hook(s_ShowMessage.Address, &showMessage);
        hooks.hook(s_MessageShown.Address, &messageShown);
        hooks.hook(s_StartWork.Address, &startWork);
        hooks.hook(s_HoldExpired.Address, &checkHold);
        hooks.hook(s_HoldAnswered.Address, &answerHold);
    }
}
