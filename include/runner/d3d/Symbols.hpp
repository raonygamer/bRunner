#pragma once

#include <runner/game/Revision.hpp>

#include <bjit/guest/Memory.hpp>

// BLACK's Direct3D 8 library (XDK 5849, USA default.xbe), compiled with link-time code
// generation: some functions take arguments in registers. Each function is named as the
// XDK names it, with its calling convention and the code that shows what it is.
namespace runner::d3d::symbols
{
    using bjit::guest::Address;

    // HRESULT stdcall (Adapter, DeviceType, hFocusWindow, BehaviorFlags,
    // pPresentationParameters, ppReturnedDeviceInterface). Stores the static device in
    // D3D_pDevice at 0x26C662, initializes it at 0x26C678, and returns it at 0x26C6BA.
    constexpr game::Address Direct3D_CreateDevice{ 0x0026C620 };

    // Returns the push pointer in EAX, no arguments. Calls D3D_MakeRequestedSpace with
    // half the kickoff size at 0x26CF0A; the title's inlined state calls reach it when the
    // push pointer passes the threshold.
    constexpr game::Address D3DDevice_MakeSpace{ 0x0026CF00 };

    // Returns the push pointer in EAX; EAX the bytes needed, one stack argument the bytes
    // wanted, removed by the callee (ret 4 at 0x26CDFA). Moves the push pointer past
    // [D3D_pDevice + 0x24] once it nears the end at [+ 0x28] (0x26CE17 to 0x26CE61).
    constexpr game::Address D3D_MakeRequestedSpace{ 0x0026CDC0 };

    // EDX the device, no stack arguments. Hands the pushed methods to the GPU: writes the
    // push pointer's physical address to the FIFO at 0x26CF38.
    constexpr game::Address CDevice_KickOff{ 0x0026CF10 };

    // void stdcall (Time, Flags). Waits until the GPU's time at [[D3D_pDevice + 0x30]]
    // passes Time (0x26CC17 to 0x26CC2E, the wait loop at 0x26CD80).
    constexpr game::Address D3D_BlockOnTime{ 0x0026CC10 };

    // void stdcall (pRenderTarget, pNewZStencil), ret 8 at 0x26A71E. Keeps the surfaces at
    // [D3D_pDevice + 0x1A04] and [+ 0x1A08] (0x26A499, 0x26A4C1) and pushes their offsets
    // and pitches (0x26A548 to 0x26A61F); a null render target keeps the current one
    // (0x26A435).
    constexpr game::Address D3DDevice_SetRenderTarget{ 0x0026A420 };

    // ESI the resource, no stack arguments. Drops one of the library's internal references
    // (0x26C460), a surface's last one also its parent texture's (0x26C42F to 0x26C445),
    // and destroys what no reference holds any more (0x26C449, 0x26C459).
    constexpr game::Address D3D_InternalRelease{ 0x0026C410 };

    // ECX the depth surface, EAX where to store. Stores the depth buffer's largest value as
    // a float, from the table at 0x26D4AC by the surface's format (0x26D480 to 0x26D487).
    constexpr game::Address D3D_StoreDepthScale{ 0x0026D480 };

    // ESI the surface; returns its pitch in EAX (0x26A240), which
    // D3DDevice_SetRenderTarget stores as the depth pitch (0x26A507).
    constexpr game::Address D3D_SurfacePitch{ 0x0026A240 };

    // ECX the render target, ESI the depth surface or null; returns the value of
    // NV097_SET_SURFACE_FORMAT for them in EAX (0x26D370), which D3DDevice_SetRenderTarget
    // keeps at [D3D_pDevice + 0x1A0C] (0x26A6FA).
    constexpr game::Address D3D_SurfaceFormat{ 0x0026D370 };

    // EAX the device, one stack argument: the viewport to set. Computes the render target's
    // shape at [device + 0x954] to [+ 0x960] (0x26F08F to 0x26F0A7), pushes the surface
    // format (0x26F0DE) and ends in D3DDevice_SetViewport with the viewport (0x26F196).
    constexpr game::Address D3D_UpdateTargetShape{ 0x0026EE80 };

    // void stdcall (Value), ret 4 at 0x26E0DE. Keeps render state 0x9F (0x26E0D7), and
    // pushes it when the render target's format needs it (0x26E077 to 0x26E0CD).
    constexpr game::Address D3DDevice_SetRenderState_Dxt1NoiseEnable{ 0x0026E060 };

    /// Pushes dirty state and vertex streams for a draw from vertex buffers.
    /// @note stdcall (Device, IndexBase). Tests dirty flags at 0x270A61 and returns with RET 8 at 0x270B65 or 0x270BDE.
    constexpr game::Address CDevice_SetStateVB{ 0x00270A40 };

    /// Pushes dirty state and prepares vertex packing for an inline draw.
    /// @note Device in ESI, no stack arguments. Computes the inline layout at 0x270C70–0x270D31.
    constexpr game::Address CDevice_SetStateUP{ 0x00270BF0 };

    // void stdcall (Flags), ret 4 at 0x26C9DF. Pushes a fence and advances the device's time
    // (0x26C927 to 0x26C9BF).
    constexpr game::Address D3D_SetFence{ 0x0026C920 };

    /// D3DDevice_DrawVertices, stdcall (PrimitiveType, StartVertex, VertexCount).
    /// @note Emits NV097_DRAW_ARRAYS and returns with RET 12 at 0x269F0C.
    constexpr game::Address D3DDevice_DrawVertices{ 0x00269E40 };

    /// Submission starts after the call to CDevice_SetStateVB(device, 0) at 0x269E4C.
    constexpr game::Address DrawVerticesSubmit = D3DDevice_DrawVertices + 0x11;

    /// D3DDevice_DrawIndexedVertices, stdcall (PrimitiveType, VertexCount, pIndexData).
    /// @note Emits NV097_ARRAY_ELEMENT16/32 and returns with RET 12 at 0x26A1DE.
    constexpr game::Address D3DDevice_DrawIndexedVertices{ 0x00269F10 };

    /// Submission starts after the call to CDevice_SetStateVB(device, IndexBase) at 0x269F26.
    constexpr game::Address DrawIndexedVerticesSubmit = D3DDevice_DrawIndexedVertices + 0x1B;

    /// D3DDevice_DrawVerticesUP, stdcall (PrimitiveType, VertexCount, VertexStreamZeroData, VertexStreamZeroStride).
    /// @note Emits NV097_INLINE_ARRAY and returns with RET 16 at 0x269E2F.
    constexpr game::Address D3DDevice_DrawVerticesUP{ 0x00269C90 };

    /// Submission starts after the call to CDevice_SetStateUP with the device in ESI at 0x269CA2.
    constexpr game::Address DrawVerticesUPSubmit = D3DDevice_DrawVerticesUP + 0x17;

    // DWORD stdcall (Flags), ret 4 at 0x277480. Shows the back buffer: pushes the flip
    // (0x276E80) and hands it to the GPU miniport, which changes display mode through the
    // GPU's registers (0x277130). Returns the swap count [D3D_pDevice + 0x2478] (0x277479).
    constexpr game::Address D3DDevice_Swap{ 0x002773A0 };
}
