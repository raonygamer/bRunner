#pragma once

#include <bjit/guest/HostCall.hpp>

#include <array>
#include <cstddef>
#include <cstdint>

/// The saved registers below each draw's stdcall frame, after the XDK has prepared the state.
namespace runner::d3d
{
    /// D3DDevice_DrawVertices saves EBX, ESI and EDI at 0x269E40–0x269E48.
    struct DrawVerticesFrame
    {
        std::uint32_t EDI; ///< Caller's EDI.
        std::uint32_t ESI; ///< Caller's ESI.
        std::uint32_t EBX; ///< Caller's EBX.

        /// Restores the registers and exposes the return address and draw arguments.
        /// @param frame The binding after CDevice_SetStateVB.
        static void Restore(bjit::guest::CallFrame& frame)
        {
            using bjit::guest::Register;
            auto& stack = frame.GetRegister(Register::ESP);
            const auto& saved = *bjit::guest::ToPointer<const DrawVerticesFrame>(stack);
            frame.GetRegister(Register::EDI) = saved.EDI;
            frame.GetRegister(Register::ESI) = saved.ESI;
            frame.GetRegister(Register::EBX) = saved.EBX;
            stack += sizeof(saved);
        }
    };

    /// D3DDevice_DrawIndexedVertices saves EBP, reserves eight bytes and saves EBX and ESI at 0x269F10–0x269F17.
    struct DrawIndexedVerticesFrame
    {
        std::uint32_t ESI;               ///< Caller's ESI.
        std::uint32_t EBX;               ///< Caller's EBX.
        std::array<std::byte, 8> Locals; ///< The library's local variables.
        std::uint32_t EBP;               ///< Caller's frame pointer.

        /// Restores the registers and exposes the return address and draw arguments.
        /// @param frame The binding after CDevice_SetStateVB.
        static void Restore(bjit::guest::CallFrame& frame)
        {
            using bjit::guest::Register;
            auto& stack = frame.GetRegister(Register::ESP);
            const auto& saved = *bjit::guest::ToPointer<const DrawIndexedVerticesFrame>(stack);
            frame.GetRegister(Register::ESI) = saved.ESI;
            frame.GetRegister(Register::EBX) = saved.EBX;
            frame.GetRegister(Register::EBP) = saved.EBP;
            stack += sizeof(saved);
        }
    };

    /// D3DDevice_DrawVerticesUP saves EBP, reserves 20 bytes and saves EBX, ESI and EDI at 0x269C90–0x269C9E.
    struct DrawVerticesUPFrame
    {
        std::uint32_t EDI;                ///< Caller's EDI.
        std::uint32_t ESI;                ///< Caller's ESI.
        std::uint32_t EBX;                ///< Caller's EBX.
        std::array<std::byte, 20> Locals; ///< The library's local variables.
        std::uint32_t EBP;                ///< Caller's frame pointer.

        /// Restores the registers and exposes the return address and draw arguments.
        /// @param frame The binding after CDevice_SetStateUP.
        static void Restore(bjit::guest::CallFrame& frame)
        {
            using bjit::guest::Register;
            auto& stack = frame.GetRegister(Register::ESP);
            const auto& saved = *bjit::guest::ToPointer<const DrawVerticesUPFrame>(stack);
            frame.GetRegister(Register::EDI) = saved.EDI;
            frame.GetRegister(Register::ESI) = saved.ESI;
            frame.GetRegister(Register::EBX) = saved.EBX;
            frame.GetRegister(Register::EBP) = saved.EBP;
            stack += sizeof(saved);
        }
    };

    static_assert(sizeof(DrawVerticesFrame) == 12);
    static_assert(sizeof(DrawIndexedVerticesFrame) == 20);
    static_assert(sizeof(DrawVerticesUPFrame) == 36);
}
