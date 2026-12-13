#pragma once

#include <runner/game/Revision.hpp>

#include <bjit/guest/Memory.hpp>

/// Direct3D entry points and draw submission sites in BLACK.
///
/// @note BLACK's Direct3D 8 library (XDK 5849, USA default.xbe) uses link-time code generation, so some functions
///       take arguments in registers. Each entry uses the XDK name and records its calling convention and
///       identifying code.
namespace runner::d3d::symbols
{
    using bjit::guest::Address;

    /// Initializes the library's single device and returns it to the caller.
    ///
    /// @note HRESULT stdcall (Adapter, DeviceType, hFocusWindow, BehaviorFlags, pPresentationParameters,
    ///       ppReturnedDeviceInterface). Stores the static device in D3D_pDevice at 0x26C662, initializes it at
    ///       0x26C678, and returns it at 0x26C6BA.
    constexpr game::Address Direct3D_CreateDevice{ 0x0026C620 };

    /// Obtains room for more methods when an inline writer reaches its threshold.
    ///
    /// @note No arguments, returns the push pointer in EAX. Calls D3D_MakeRequestedSpace with half the kickoff
    ///       size at 0x26CF0A. The title's inline state calls reach it when the push pointer passes the
    ///       threshold.
    constexpr game::Address D3DDevice_MakeSpace{ 0x0026CF00 };

    /// Reserves space for a batch of methods and returns the next write address.
    ///
    /// @note EAX holds the required bytes on entry and the push pointer on return. The callee removes the one
    ///       stack argument giving the desired byte count (ret 4 at 0x26CDFA). Moves the cursor past [D3D_pDevice
    ///       + 0x24] as it approaches the end at [+ 0x28] (0x26CE17 to 0x26CE61).
    constexpr game::Address D3D_MakeRequestedSpace{ 0x0026CDC0 };

    /// Submits the methods written so far.
    ///
    /// @note Device in EDX, no stack arguments. Writes the push pointer's physical address to the FIFO at
    ///       0x26CF38.
    constexpr game::Address CDevice_KickOff{ 0x0026CF10 };

    /// Waits for work before a fence to complete.
    ///
    /// @note void stdcall (Time, Flags). Waits until the GPU's time at [[D3D_pDevice + 0x30]] passes Time
    ///       (0x26CC17 to 0x26CC2E, the wait loop at 0x26CD80).
    constexpr game::Address D3D_BlockOnTime{ 0x0026CC10 };

    /// Binds the color and depth surfaces for subsequent draws and clears.
    ///
    /// @note void stdcall (pRenderTarget, pNewZStencil), ret 8 at 0x26A71E. Keeps the surfaces at [D3D_pDevice +
    ///       0x1A04] and [+ 0x1A08] (0x26A499, 0x26A4C1) and pushes their offsets and pitches (0x26A548 to
    ///       0x26A61F). A null render target keeps the current one (0x26A435).
    constexpr game::Address D3DDevice_SetRenderTarget{ 0x0026A420 };

    /// Releases the device's hold on a resource and its backing texture.
    ///
    /// @note Resource in ESI, no stack arguments. Drops an internal reference (0x26C460). The last such reference
    ///       to a surface also releases its parent texture (0x26C42F to 0x26C445). Unreferenced resources are
    ///       destroyed at 0x26C449 and 0x26C459.
    constexpr game::Address D3D_InternalRelease{ 0x0026C410 };

    /// Writes the depth range for a surface's format.
    ///
    /// @note ECX the depth surface, EAX where to store. Stores the depth buffer's largest value as a float, from
    ///       the table at 0x26D4AC by the surface's format (0x26D480 to 0x26D487).
    constexpr game::Address D3D_StoreDepthScale{ 0x0026D480 };

    /// Measures the byte stride between rows of a surface.
    ///
    /// @note Surface in ESI, pitch returned in EAX at 0x26A240. D3DDevice_SetRenderTarget stores the depth pitch
    ///       at 0x26A507.
    constexpr game::Address D3D_SurfacePitch{ 0x0026A240 };

    /// Encodes the color and depth surfaces for the 3D class.
    ///
    /// @note Render target in ECX, depth surface or null in ESI. Returns NV097_SET_SURFACE_FORMAT in EAX
    ///       (0x26D370). D3DDevice_SetRenderTarget stores it at [D3D_pDevice + 0x1A0C] (0x26A6FA).
    constexpr game::Address D3D_SurfaceFormat{ 0x0026D370 };

    /// Recomputes the target dimensions and sample scales and resets the viewport.
    ///
    /// @note Device in EAX and viewport as the only stack argument. Computes the render target's shape at [device
    ///       + 0x954] to [+ 0x960] (0x26F08F to 0x26F0A7), pushes the surface format (0x26F0DE) and ends in
    ///       D3DDevice_SetViewport with the viewport (0x26F196).
    constexpr game::Address D3D_UpdateTargetShape{ 0x0026EE80 };

    /// Applies DXT1 noise according to the current render target format.
    ///
    /// @note void stdcall (Value), ret 4 at 0x26E0DE. Keeps render state 0x9F (0x26E0D7), and pushes it when the
    ///       render target's format needs it (0x26E077 to 0x26E0CD).
    constexpr game::Address D3DDevice_SetRenderState_Dxt1NoiseEnable{ 0x0026E060 };

    /// Pushes dirty state and vertex streams for a draw from vertex buffers.
    ///
    /// @note stdcall (Device, IndexBase). Tests dirty flags at 0x270A61 and returns with RET 8 at 0x270B65 or 0x270BDE.
    constexpr game::Address CDevice_SetStateVB{ 0x00270A40 };

    /// Pushes dirty state and prepares vertex packing for an inline draw.
    ///
    /// @note Device in ESI, no stack arguments. Computes the inline layout at 0x270C70–0x270D31.
    constexpr game::Address CDevice_SetStateUP{ 0x00270BF0 };

    /// Inserts a fence and advances the device clock.
    ///
    /// @note void stdcall (Flags), ret 4 at 0x26C9DF. Pushes a fence and advances the device's time (0x26C927 to
    ///       0x26C9BF).
    constexpr game::Address D3D_SetFence{ 0x0026C920 };

    /// Draws a contiguous range from the bound vertex streams.
    ///
    /// @note D3DDevice_DrawVertices, stdcall (PrimitiveType, StartVertex, VertexCount). Emits NV097_DRAW_ARRAYS
    ///       and returns with RET 12 at 0x269F0C.
    constexpr game::Address D3DDevice_DrawVertices{ 0x00269E40 };

    /// Submits the range with the vertex streams already bound.
    ///
    /// @note Submission starts after the call to CDevice_SetStateVB(device, 0) at 0x269E4C.
    constexpr game::Address DrawVerticesSubmit = D3DDevice_DrawVertices + 0x11;

    /// Draws the vertices selected by the supplied indices.
    ///
    /// @note D3DDevice_DrawIndexedVertices, stdcall (PrimitiveType, VertexCount, pIndexData). Emits
    ///       NV097_ARRAY_ELEMENT16/32 and returns with RET 12 at 0x26A1DE.
    constexpr game::Address D3DDevice_DrawIndexedVertices{ 0x00269F10 };

    /// Submits the indices after the library has applied the base vertex.
    ///
    /// @note Submission starts after the call to CDevice_SetStateVB(device, IndexBase) at 0x269F26.
    constexpr game::Address DrawIndexedVerticesSubmit = D3DDevice_DrawIndexedVertices + 0x1B;

    /// Draws vertices supplied inline by the caller.
    ///
    /// @note D3DDevice_DrawVerticesUP, stdcall (PrimitiveType, VertexCount, VertexStreamZeroData,
    ///       VertexStreamZeroStride). Emits NV097_INLINE_ARRAY and returns with RET 16 at 0x269E2F.
    constexpr game::Address D3DDevice_DrawVerticesUP{ 0x00269C90 };

    /// Submits inline vertices using the packing layout prepared by the library.
    ///
    /// @note Submission starts after the call to CDevice_SetStateUP with the device in ESI at 0x269CA2.
    constexpr game::Address DrawVerticesUPSubmit = D3DDevice_DrawVerticesUP + 0x17;

    /// Presents the back buffer and reports the running swap count.
    ///
    /// @note DWORD stdcall (Flags), ret 4 at 0x277480. Pushes the flip (0x276E80) and hands it to the GPU
    ///       miniport, which changes display mode through the GPU's registers (0x277130). Returns the swap count
    ///       [D3D_pDevice + 0x2478] (0x277479).
    constexpr game::Address D3DDevice_Swap{ 0x002773A0 };
}
