#pragma once

#include <runner/game/Revision.hpp>

#include <bjit/guest/Memory.hpp>

#include <array>
#include <cstddef>
#include <cstdint>

// Direct3D structures the title shares with its library, as XDK 5849 lays them out.
namespace runner::d3d::layout
{
    using bjit::guest::Address;

    // A kernel dispatcher object's header, all a KEVENT is: a notification event (type 0)
    // or a synchronization event (type 1), its size in dwords, its signal state, and the
    // list of threads waiting on it.
    struct KernelEvent
    {
        std::uint8_t Type;
        std::uint8_t Absolute;
        std::uint8_t Size;
        std::uint8_t Inserted;
        std::int32_t SignalState;
        Address WaitListFlink;
        Address WaitListBlink;

        static constexpr std::uint8_t NotificationEvent = 0;
    };

    static_assert(sizeof(KernelEvent) == 0x10);

    // The library's settings for the device it creates.
    struct Settings
    {
        // The push buffer's size; Direct3D_CreateDevice makes it 0x80000 when the title
        // set none (0x26C629).
        static constexpr game::Address PushBufferSize{ 0x0027CEB4 };
        static constexpr std::uint32_t DefaultPushBufferSize = 0x80000;
    };

    // D3D__RenderState, the library's copy of each render state, which
    // D3DDevice_SetRenderState writes (0x26E5FD, 0x26E622).
    struct RenderState
    {
        static constexpr game::Address Base{ 0x0027C008 };
        // D3DRS_PRESENTATIONINTERVAL, 0x7F: the device's initialization sets it from
        // D3DPRESENT_PARAMETERS (0x27297F), and each swap reads it (0x276E40).
        static constexpr game::Address PresentationInterval = Base + 0x7F * 4;
        // D3DRS_ZENABLE and D3DRS_STENCILENABLE, which D3DDevice_SetRenderTarget turns into
        // the depth and stencil tests for a target with a depth buffer (0x26A67B, 0x26A6A2).
        static constexpr game::Address ZEnable = Base + 0x8F * 4;
        static constexpr game::Address StencilEnable = Base + 0x90 * 4;
        // D3DRS_DXT1NOISEENABLE (D3DDevice_SetRenderState_Dxt1NoiseEnable 0x26E0D7).
        static constexpr game::Address Dxt1NoiseEnable = Base + 0x9F * 4;
        // D3DRS_YUVENABLE (D3DDevice_SetRenderState_YuvEnable 0x26E0FB).
        static constexpr game::Address YuvEnable = Base + 0xA0 * 4;
        // D3DZB_USEW, the value of D3DRS_ZENABLE for a W buffer.
        static constexpr std::uint32_t UseW = 2;
    };

    // The viewports the library sets.
    struct Viewport
    {
        // The whole render target, which D3DDevice_SetRenderTarget resets the viewport to
        // (0x26A700).
        static constexpr game::Address WholeTarget{ 0x0027860C };
    };

    // D3DGAMMARAMP: what the display maps each channel's value to.
    struct GammaRamp
    {
        static constexpr std::uint32_t Entries = 256;

        std::array<std::uint8_t, Entries> Red;
        std::array<std::uint8_t, Entries> Green;
        std::array<std::uint8_t, Entries> Blue;
    };

    static_assert(sizeof(GammaRamp) == 0x300);

    // A run of a vertex D3DDevice_DrawVerticesUP copies.
    struct UPSpan
    {
        // At most one per vertex shader input (0x270D00).
        static constexpr std::uint32_t Limit = 16;

        std::uint32_t Words;
        std::int32_t Skip;
    };

    // The library's static device, CDevice. Offsets are shown by BLACK's code at the
    // addresses given; the rest of the device is padding until a replacement needs it.
    struct Device
    {
        // The static device, and the D3D_pDevice global that points at it once created
        // (Direct3D_CreateDevice 0x26C659 and 0x26C662).
        static constexpr game::Address Instance{ 0x00279B50 };
        static constexpr game::Address InstancePointer{ 0x0027BFF8 };
        // Direct3D_CreateDevice clears 0x928 dwords on failure (0x26C69A).
        static constexpr std::uint32_t Size = 0x24A0;
        // The vertex shader object for FVF vertices (D3DDevice_SetVertexShader 0x26975A).
        static constexpr game::Address FVFShader{ 0x00279640 };
        // State the library pushes again before the next draw, a bit for each kind; a
        // finished swap marks these (D3DDevice_Swap 0x277456).
        static constexpr game::Address DirtyFlags{ 0x0027C000 };
        static constexpr std::uint32_t DirtyAfterSwap = 0x00FF1000;

        // Where the next method goes; the inlined state calls write there and advance it
        // (D3D_SetFence 0x26C927 to 0x26C989).
        Address Push;
        // Past it, they make space first (D3D_SetFence 0x26C929).
        Address PushThreshold;
        // Direct3D_CreateDevice ors BehaviorFlags & 0x10 into it (0x26C656 to 0x26C672).
        std::uint32_t Flags;
        // Set while a flip waits to be stalled on, which D3DDevice_SetRenderTarget pushes
        // and clears when the back buffer becomes the target again (0x26A6CB to 0x26A6E7).
        static constexpr std::uint32_t FlipStallPending = 0x100;
        // Set while D3DDevice_DrawIndexedVertices and D3DDevice_DrawVerticesUP push their
        // vertices (0x269F34, 0x269CE8); both clear it and the next bit when done
        // (0x26A1C2, 0x269E14).
        static constexpr std::uint32_t Drawing = 0x800;
        // Asks for a fence after the next such draw, which they set (0x26A1C8 to 0x26A1D6).
        static constexpr std::uint32_t FenceAfterDraw = 0x1000;
        std::array<std::uint8_t, 0x1C - 0x0C> Unknown0C;
        // The base vertex index of D3DDevice_SetIndices, inlined in the title, which
        // D3DDevice_DrawIndexedVertices hands CDevice_SetStateVB (0x269F1E).
        std::uint32_t IndexBase;
        std::array<std::uint8_t, 0x4> Unknown20;
        // The push buffer (D3D_MakeRequestedSpace 0x26CE4E and 0x26CE17).
        Address PushBase;
        Address PushLimit;
        // The time of the last fence, which D3D_SetFence advances by two (0x26C9BF).
        std::uint32_t Time;
        // Points at the time the GPU has reached (D3D_BlockOnTime 0x26CC17).
        Address GPUTime;
        std::array<std::uint8_t, 0x794 - 0x34> Unknown34;
        // The vertex shader in use: a handle's object, or the library's FVF shader
        // object while the title uses an FVF (D3DDevice_SetVertexShader 0x269721 and
        // 0x26975A to 0x2697AA).
        Address VertexShader;
        std::array<std::uint8_t, 0x948 - 0x798> Unknown798;
        // The render target's shape, which D3DDevice_SetRenderTarget keeps and the
        // library's viewport, scissor and surface state read.
        // The depth buffer's largest value as a float: 65535 for 16-bit formats, 16777215
        // for 24-bit ones (the table at 0x26D4AC that 0x26A4F9 reaches).
        float DepthScale;
        // The depth buffer's pitch, which NV097_SET_SURFACE_PITCH takes in its high half
        // (0x26A507, 0x26A5A7).
        std::uint32_t DepthPitch;
        std::array<std::uint8_t, 0x4> Unknown950;
        // The render target's width and height in pixels, halved by multisampling
        // (0x26F0A1); D3DDevice_SetScissors makes the surface clip of them (0x26B8E8).
        std::uint32_t TargetWidth;
        std::uint32_t TargetHeight;
        // How many samples a pixel spans across and down (0x26F08F); D3DDevice_SetViewport
        // scales the viewport by them (0x26AD01, 0x26AD55).
        float SampleScaleX;
        float SampleScaleY;
        std::array<std::uint8_t, 0x96C - 0x964> Unknown964;
        // How many samples a pixel of the back buffer spans across and down, which
        // D3D_UpdateTargetShape makes the sample scale while the back buffer is the render
        // target (0x26EE9B, 0x26EEA1 to 0x26F099).
        float BackBufferScaleX;
        float BackBufferScaleY;
        std::array<std::uint8_t, 0xBC8 - 0x974> Unknown974;
        // How D3DDevice_DrawVerticesUP packs a vertex of the title's for the GPU, which
        // CDevice_SetStateUP works out from the vertex shader's inputs (0x270C70 to
        // 0x270D31): the words a packed vertex has, the offset of the first input in the
        // title's vertex, and the spans to copy in order, each some words then a skip in
        // bytes. The last span's skip is UPSkip plus the title's stride, which the draw
        // stores (0x269CF0 to 0x269D0D).
        std::uint32_t UPVertexWords;
        std::uint32_t UPOffset;
        std::int32_t UPSkip;
        std::array<UPSpan, UPSpan::Limit> UPSpans;
        std::uint32_t UPSpanCount;
        std::array<std::uint8_t, 0xF88 - 0xC58> UnknownC58;
        /// Texture bound at each stage, zero where unbound.
        /// @note D3DDevice_SetTexture reads and replaces the stage's address at
        ///       0x26B380 and 0x26B3B7 in the USA release, 0x26B3A0 and 0x26B3D7 in Europe.
        std::array<Address, 4> Textures;
        std::array<std::uint8_t, 0x1A04 - 0xF98> UnknownF98;
        // The surfaces D3DDevice_GetRenderTarget2 (0x26AA65) and
        // D3DDevice_GetDepthStencilSurface2 (0x26AAA5) return.
        Address RenderTarget;
        Address DepthStencil;
        // NV097_SET_SURFACE_FORMAT's value for them (D3DDevice_SetRenderTarget 0x26A6FA).
        std::uint32_t SurfaceFormat;
        std::array<std::uint8_t, 0x4> Unknown1A10;
        // The back buffer and the front buffer (XDK 5849 D3DDevice_GetBackBuffer2).
        Address BackBuffer;
        Address FrontBuffer;
        std::array<std::uint8_t, 0x4> Unknown1A1C;
        // The depth buffer the device made for the title (XDK 5849 D3D_InitDefaultState).
        Address AutoDepth;
        std::array<std::uint8_t, 0x1DB8 - 0x1A24> Unknown1A24;

        // The library's GPU miniport sits in the device at 0x1C28, its register base first
        // (D3DDevice_Swap's mode change 0x277146). These are the fields its vertical blank
        // interrupt keeps (0x273C40), which the title reads.

        // Called on each vertical blank with a D3DVBLANKDATA (0x273D0E to 0x273D35); BLACK's
        // D3DDevice_SetVerticalBlankCallback (0xC0FA0) is never called.
        Address VerticalBlankCallback;
        // Set on each vertical blank (0x273D08); D3DDevice_BlockUntilVerticalBlank (0xC0FB0)
        // resets it and waits on it. A notification event, made signalled (0x272F87).
        KernelEvent VerticalBlankEvent;
        // The miniport's other event, made the same way (0x272F73).
        KernelEvent MiniportEvent;
        std::array<std::uint8_t, 0x1DE4 - 0x1DDC> Unknown1DDC;
        // Swaps shown, which D3DVBLANKDATA reports (0x273D1E).
        std::uint32_t FlipCount;
        // Vertical blanks so far (0x273C66 to 0x273C73), which
        // D3DDevice_GetDisplayFieldStatus returns (0x26B615).
        std::uint32_t VerticalBlankCount;
        std::array<std::uint8_t, 0x1E04 - 0x1DEC> Unknown1DEC;
        // Two gamma ramps, one per swap parity: the title's D3DDevice_SetGammaRamp,
        // inlined at 0x17643F, copies its ramp into the one of the swap being drawn when
        // it differs from the current one, makes it current and marks it pending. The
        // vertical blank interrupt loads a pending ramp into the display when that swap
        // shows (0x273BC1 to 0x273BEF). The miniport's start makes both identities
        // (0x27315A, 0x273223).
        std::array<GammaRamp, 2> GammaRamps;
        std::array<std::uint32_t, 2> GammaRampPending;
        std::uint32_t CurrentGammaRamp;
        std::array<std::uint8_t, 0x2478 - 0x2410> Unknown2410;
        // Swaps so far, which D3DDevice_Swap counts and returns (0x277400, 0x277479).
        std::uint32_t SwapCount;
        std::array<std::uint8_t, Size - 0x247C> Unknown247C;
    };

    static_assert(offsetof(Device, PushBase) == 0x24);
    static_assert(offsetof(Device, Time) == 0x2C);
    static_assert(offsetof(Device, GPUTime) == 0x30);
    static_assert(offsetof(Device, IndexBase) == 0x1C);
    static_assert(offsetof(Device, VertexShader) == 0x794);
    static_assert(offsetof(Device, DepthScale) == 0x948);
    static_assert(offsetof(Device, TargetWidth) == 0x954);
    static_assert(offsetof(Device, SampleScaleY) == 0x960);
    static_assert(offsetof(Device, BackBufferScaleY) == 0x970);
    static_assert(offsetof(Device, UPVertexWords) == 0xBC8);
    static_assert(offsetof(Device, UPSpans) == 0xBD4);
    static_assert(offsetof(Device, UPSpanCount) == 0xC54);
    static_assert(offsetof(Device, Textures) == 0xF88);
    static_assert(offsetof(Device, RenderTarget) == 0x1A04);
    static_assert(offsetof(Device, DepthStencil) == 0x1A08);
    static_assert(offsetof(Device, SurfaceFormat) == 0x1A0C);
    static_assert(offsetof(Device, BackBuffer) == 0x1A14);
    static_assert(offsetof(Device, FrontBuffer) == 0x1A18);
    static_assert(offsetof(Device, AutoDepth) == 0x1A20);
    static_assert(offsetof(Device, VerticalBlankCallback) == 0x1C28 + 0x190);
    static_assert(offsetof(Device, VerticalBlankEvent) == 0x1C28 + 0x194);
    static_assert(offsetof(Device, MiniportEvent) == 0x1C28 + 0x1A4);
    static_assert(offsetof(Device, FlipCount) == 0x1C28 + 0x1BC);
    static_assert(offsetof(Device, VerticalBlankCount) == 0x1C28 + 0x1C0);
    static_assert(offsetof(Device, GammaRamps) == 0x1C28 + 0x1DC);
    static_assert(offsetof(Device, GammaRampPending) == 0x2404);
    static_assert(offsetof(Device, CurrentGammaRamp) == 0x240C);
    static_assert(offsetof(Device, SwapCount) == 0x2478);
    static_assert(sizeof(Device) == Device::Size);

    // D3DPRESENT_PARAMETERS. BLACK fills it at 0x2B610 before creating its device.
    struct PresentParameters
    {
        std::uint32_t BackBufferWidth;
        std::uint32_t BackBufferHeight;
        std::uint32_t BackBufferFormat;
        std::uint32_t BackBufferCount;
        std::uint32_t MultiSampleType;
        std::uint32_t SwapEffect;
        Address DeviceWindow;
        std::uint32_t Windowed;
        std::uint32_t EnableAutoDepthStencil;
        std::uint32_t AutoDepthStencilFormat;
        std::uint32_t Flags;
        std::uint32_t FullScreenRefreshRateInHz;
        std::uint32_t FullScreenPresentationInterval;
        std::array<Address, 3> BufferSurfaces;
        Address DepthStencilSurface;
    };

    static_assert(offsetof(PresentParameters, EnableAutoDepthStencil) == 0x20);
    static_assert(offsetof(PresentParameters, BufferSurfaces) == 0x34);
    // BLACK copies 0x11 dwords of them (0x2B61E).
    static_assert(sizeof(PresentParameters) == 0x44);

    // D3DSurface: a D3DResource, then the pixel container's format and size, then the
    // texture it belongs to.
    struct Surface
    {
        // The title's references in bits 0 to 15, the type in 16 to 18, the device's own
        // references in 19 to 22 (D3DDevice_GetRenderTarget2 0x26AA71 to 0x26AA91).
        std::uint32_t Common;
        // The physical address of the pixels.
        std::uint32_t Data;
        std::uint32_t Lock;
        // NV2A texture format: DMA context, dimensions, D3DFORMAT in bits 8 to 15, levels,
        // and for swizzled surfaces log2 of the width in bits 20 to 23 and of the height in
        // 24 to 27.
        std::uint32_t Format;
        // Width - 1 in bits 0 to 11, height - 1 in 12 to 23, pitch / 64 - 1 in 24 to 31;
        // 0 for swizzled surfaces, whose shape is in Format.
        std::uint32_t Size;
        Address Parent;

        static constexpr std::uint32_t TypeMask = 0x00070000;
        static constexpr std::uint32_t TypeSurface = 0x00050000;
        static constexpr std::uint32_t DeviceReference = 0x00080000;
        static constexpr std::uint32_t DeviceReferenceMask = 0x00780000;
        // Made by the library itself, as the device's frame buffers are: the library's own
        // device initialization gives its depth buffer one reference and this flag, 0x1050001
        // (0x272E07), so that it outlives the device setting another depth buffer.
        static constexpr std::uint32_t CreatedByLibrary = 0x01000000;
    };

    static_assert(offsetof(Surface, Parent) == 0x14);
    static_assert(sizeof(Surface) == 0x18);

    // D3DTexture: a D3DResource and its pixel container's format and size, as Surface's
    // fields; TypeTexture in Common's type bits.
    struct Texture
    {
        std::uint32_t Common;
        // The physical address of the texels.
        std::uint32_t Data;
        std::uint32_t Lock;
        std::uint32_t Format;
        std::uint32_t Size;

        static constexpr std::uint32_t TypeTexture = 0x00040000;
    };

    static_assert(sizeof(Texture) == 0x14);
}
