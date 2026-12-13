#include "d3d/DrawFrame.hpp"
#include "Check.hpp"

#include <bjit/guest/Machine.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>

/// Checks the boundary between the library's state preparation and the draw bindings.
namespace runner::tests
{
    namespace
    {
        using bjit::guest::Register;

        /// Checks the saved registers and argument positions for one of the XDK prologues.
        ///
        /// @tparam Frame The draw's stack layout.
        /// @param stack The title's stack at the binding.
        /// @param saved Saved words, starting at the top of the stack.
        /// @param edi Whether the function saved EDI.
        /// @param ebp Whether it saved the frame pointer.
        template <typename Frame>
        void CheckDrawFrame(bjit::guest::Address stack, std::span<const std::uint32_t> saved, bool edi, bool ebp)
        {
            const std::uint32_t call[] = { 0x1234, 1, 2, 3, 4 };
            const auto caller = stack + static_cast<bjit::guest::Address>(saved.size_bytes());
            std::copy(saved.begin(), saved.end(), bjit::guest::ToPointer<std::uint32_t>(stack));
            bjit::guest::Store(caller, call);
            std::array<std::uint32_t, 8> registers{};
            bjit::guest::CallFrame frame(registers, 1, bjit::guest::CallingConvention::Stdcall, nullptr);
            frame.GetRegister(Register::ESP) = stack;
            Frame::Restore(frame);
            RUNNER_CHECK(frame.GetRegister(Register::ESP) == caller);
            RUNNER_CHECK(frame.GetRegister(Register::EBP) == (ebp ? 5u : 0u));
            RUNNER_CHECK(frame.GetRegister(Register::EDI) == (edi ? 7u : 0u));
            RUNNER_CHECK(frame.GetRegister(Register::ESI) == 6);
            RUNNER_CHECK(frame.GetRegister(Register::EBX) == 3);
            RUNNER_CHECK(frame.GetReturnAddress() == call[0]);
            for (unsigned i = 0; i < 4; ++i)
            {
                RUNNER_CHECK(frame.GetArgument(i) == call[i + 1]);
            }
        }

        /// Exercise all three prologues independently of which draws a particular scene uses.
        const TestCase DrawFrames("Draw bindings unwind the XDK prologue before reading the stdcall arguments", []
        {
            bjit::guest::Machine machine;
            const auto stack = machine.ReserveMemory(0x10000000, 0x20000000, 4096);
            if (!stack || !machine.CommitMemory(*stack, 4096))
            {
                RUNNER_CHECK(false);
                return;
            }
            constexpr std::uint32_t Vertices[] = { 7, 6, 3 };
            constexpr std::uint32_t Indexed[] = { 6, 3, 0, 0, 5 };
            constexpr std::uint32_t Inline[] = { 7, 6, 3, 0, 0, 0, 0, 0, 5 };
            CheckDrawFrame<d3d::DrawVerticesFrame>(*stack, Vertices, true, false);
            CheckDrawFrame<d3d::DrawIndexedVerticesFrame>(*stack, Indexed, false, true);
            CheckDrawFrame<d3d::DrawVerticesUPFrame>(*stack, Inline, true, true);
        });
    }
}
