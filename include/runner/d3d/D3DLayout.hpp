#pragma once

#include <runner/game/Revision.hpp>

#include <bjit/guest/Memory.hpp>

#include <array>
#include <cstddef>
#include <cstdint>

/// Direct3D structures the title shares with its library, as XDK 5849 lays them out.
namespace runner::d3d::layout
{
    using bjit::guest::Address;

    /// The kernel dispatcher header that makes up a KEVENT.
    struct KernelEvent
    {
        std::uint8_t Type;        ///< Dispatcher object kind, 0 for notification and 1 for synchronization events.
        std::uint8_t Absolute;    ///< Dispatcher timer flag, cleared for events.
        std::uint8_t Size;        ///< Dispatcher object size in 32-bit words.
        std::uint8_t Inserted;    ///< Dispatcher queue flag, cleared for events.
        std::int32_t SignalState; ///< Positive while the event is signalled.
        Address WaitListFlink;    ///< First waiting thread's list entry, or the list head itself when empty.
        Address WaitListBlink;    ///< Last waiting thread's list entry, or the head when empty.

        static constexpr std::uint8_t NotificationEvent = 0; ///< Event that stays signalled until explicitly reset.
    };

    static_assert(sizeof(KernelEvent) == 0x10);

    /// The library's settings for the device it creates.
    struct Settings
    {
        /// Title address of the requested push buffer size in bytes.
        ///
        /// @note Direct3D_CreateDevice defaults to 0x80000 bytes when the title leaves the size unset (0x26C629).
        static constexpr game::Address PushBufferSize{ 0x0027CEB4 };
        /// Bytes to allocate for methods when PushBufferSize is zero.
        static constexpr std::uint32_t DefaultPushBufferSize = 0x80000;
    };

    /// Locations of the state cached by the XDK for subsequent draws and swaps.
    ///
    /// @note D3D__RenderState, the library's copy of each render state, which D3DDevice_SetRenderState writes
    ///       (0x26E5FD, 0x26E622).
    struct RenderState
    {
        static constexpr game::Address Base{ 0x0027C008 }; ///< First 32-bit entry of D3D__RenderState.
        /// Swap interval currently selected by the title.
        ///
        /// @note Device initialization sets D3DRS_PRESENTATIONINTERVAL (0x7F) from D3DPRESENT_PARAMETERS at
        ///       0x27297F. Each swap reads it at 0x276E40.
        static constexpr game::Address PresentationInterval = Base + 0x7F * 4;
        /// Depth test mode to restore with a depth surface.
        ///
        /// @note D3DDevice_SetRenderTarget applies D3DRS_ZENABLE at 0x26A67B when the target has a depth buffer.
        static constexpr game::Address ZEnable = Base + 0x8F * 4;
        /// Stencil test request applied when binding a depth surface.
        ///
        /// @note D3DDevice_SetRenderTarget reads D3DRS_STENCILENABLE at 0x26A6A2.
        static constexpr game::Address StencilEnable = Base + 0x90 * 4;
        /// Requested DXT1 noise state across render target changes.
        ///
        /// @note D3DRS_DXT1NOISEENABLE (D3DDevice_SetRenderState_Dxt1NoiseEnable 0x26E0D7).
        static constexpr game::Address Dxt1NoiseEnable = Base + 0x9F * 4;
        /// Enables color space conversion when rebuilding the surface controls.
        ///
        /// @note D3DRS_YUVENABLE (D3DDevice_SetRenderState_YuvEnable 0x26E0FB).
        static constexpr game::Address YuvEnable = Base + 0xA0 * 4;
        /// D3DZB_USEW, the value of D3DRS_ZENABLE for a W buffer.
        static constexpr std::uint32_t UseW = 2;
    };

    /// The viewports the library sets.
    struct Viewport
    {
        /// Address of the viewport covering the entire surface.
        ///
        /// @note The whole render target, which D3DDevice_SetRenderTarget resets the viewport to (0x26A700).
        static constexpr game::Address WholeTarget{ 0x0027860C };
    };

    /// D3DGAMMARAMP maps each input color channel to its display intensity.
    struct GammaRamp
    {
        static constexpr std::uint32_t Entries = 256; ///< Number of possible input values for one 8-bit channel.

        std::array<std::uint8_t, Entries> Red;   ///< Red intensity indexed by the original red byte.
        std::array<std::uint8_t, Entries> Green; ///< Green intensity indexed by the original green byte.
        std::array<std::uint8_t, Entries> Blue;  ///< Blue intensity indexed by the original blue byte.
    };

    static_assert(sizeof(GammaRamp) == 0x300);

    /// A run of a vertex D3DDevice_DrawVerticesUP copies.
    struct UPSpan
    {
        /// Maximum number of disjoint runs in a single vertex.
        ///
        /// @note At most one per vertex shader input (0x270D00).
        static constexpr std::uint32_t Limit = 16;

        std::uint32_t Words; ///< Consecutive 32-bit words to copy to the inline array.
        std::int32_t Skip;   ///< Signed byte adjustment after the run to reach the next input or vertex.
    };

    /// D3DLIGHT8 copied into the first 26 words of a device light record.
    /// @note SetLight at 0x26AE50. RenderWare supplies local lights at 0x46E25.
    struct Light
    {
        std::uint32_t Type;               ///< Point, spot or directional.
        std::array<float, 4> Diffuse;     ///< RGBA incident colour.
        std::array<float, 4> Specular;    ///< Highlight colour.
        std::array<float, 4> Ambient;     ///< Ambient contribution.
        std::array<float, 3> Position;    ///< World origin.
        std::array<float, 3> Direction;   ///< World emission axis.
        float Range;                      ///< Maximum reach.
        float Falloff;                    ///< Spotlight exponent.
        std::array<float, 3> Attenuation; ///< Constant, linear and quadratic coefficients.
        float Theta;                      ///< Full inner angle in radians.
        float Phi;                        ///< Full outer angle in radians.
    };

    static_assert(sizeof(Light) == 0x68);
    static_assert(offsetof(Light, Position) == 0x34);
    static_assert(offsetof(Light, Phi) == 0x64);

    /// The library's static device, CDevice.
    ///
    /// @note The addresses below identify where BLACK accesses each field. Unmapped regions preserve the
    ///       remaining offsets.
    struct Device
    {
        /// Address of the static CDevice storage.
        ///
        /// @note The static device, and the D3D_pDevice global that points at it once created
        ///       (Direct3D_CreateDevice 0x26C659 and 0x26C662).
        static constexpr game::Address Instance{ 0x00279B50 };
        /// Address of D3D_pDevice, which points to Instance once the device exists.
        static constexpr game::Address InstancePointer{ 0x0027BFF8 };
        /// Byte extent of the static CDevice storage.
        ///
        /// @note Direct3D_CreateDevice clears 0x928 dwords on failure (0x26C69A).
        static constexpr std::uint32_t Size = 0x24A0;
        /// Fallback object for a fixed vertex format.
        ///
        /// @note The vertex shader object for FVF vertices (D3DDevice_SetVertexShader 0x26975A).
        static constexpr game::Address FVFShader{ 0x00279640 };
        /// Address of the mask of state to resend before drawing.
        ///
        /// @note D3DDevice_Swap marks a bit for each kind of state to resend when the swap finishes (0x277456).
        static constexpr game::Address DirtyFlags{ 0x0027C000 };
        /// State groups invalidated by finishing a swap.
        ///
        /// @note D3DDevice_Swap marks these bits at 0x277456.
        static constexpr std::uint32_t DirtyAfterSwap = 0x00FF1000;

        /// Write cursor shared by inline calls and the replacement.
        ///
        /// @note Inlined state calls write the next method here and advance the pointer, as seen in D3D_SetFence
        ///       at 0x26C927 to 0x26C989.
        Address Push;
        /// Address at which writers must request more space.
        ///
        /// @note D3D_SetFence checks the cursor against this address at 0x26C929.
        Address PushThreshold;
        /// Device creation and pending draw and flip flags.
        ///
        /// @note Direct3D_CreateDevice merges BehaviorFlags & 0x10 into this word (0x26C656 to 0x26C672).
        std::uint32_t Flags;
        /// Requests a stall on the next bind of the back buffer.
        ///
        /// @note When rebinding the back buffer, D3DDevice_SetRenderTarget pushes the requested stall and clears
        ///       the bit (0x26A6CB to 0x26A6E7).
        static constexpr std::uint32_t FlipStallPending = 0x100;
        /// Marks an indexed or inline submission in progress.
        ///
        /// @note D3DDevice_DrawIndexedVertices and D3DDevice_DrawVerticesUP set this bit while pushing vertices
        ///       (0x269F34, 0x269CE8). Both clear it and FenceAfterDraw when done (0x26A1C2, 0x269E14).
        static constexpr std::uint32_t Drawing = 0x800;
        /// Requests a fence when the current submission ends.
        ///
        /// @note The indexed draw inserts the requested fence at 0x26A1C8 to 0x26A1D6.
        static constexpr std::uint32_t FenceAfterDraw = 0x1000;
        std::array<std::uint8_t, 0x1C - 0x0C> Unknown0C; ///< Unmapped bytes before IndexBase.
        /// Vertex offset applied to indices by the library.
        ///
        /// @note The base vertex index of D3DDevice_SetIndices, inlined in the title, which
        ///       D3DDevice_DrawIndexedVertices hands CDevice_SetStateVB (0x269F1E).
        std::uint32_t IndexBase;
        std::array<std::uint8_t, 0x4> Unknown20; ///< Unmapped bytes before PushBase.
        /// Start of the storage for methods.
        ///
        /// @note The push buffer (D3D_MakeRequestedSpace 0x26CE4E and 0x26CE17).
        Address PushBase;
        /// Address just beyond the push buffer.
        ///
        /// @note D3D_MakeRequestedSpace checks this bound at 0x26CE17.
        Address PushLimit;
        /// Most recent fence issued by the device.
        ///
        /// @note The time of the last fence, which D3D_SetFence advances by two (0x26C9BF).
        std::uint32_t Time;
        /// Address of the latest fence reached by the GPU.
        ///
        /// @note Points at the time the GPU has reached (D3D_BlockOnTime 0x26CC17).
        Address GPUTime;
        std::array<std::uint8_t, 0x794 - 0x34> Unknown34; ///< Unmapped bytes before VertexShader.
        /// Active shader object, including the fallback for fixed vertex formats.
        ///
        /// @note D3DDevice_SetVertexShader selects the object behind the handle at 0x269721 or the library's FVF
        ///       object at 0x26975A to 0x2697AA.
        Address VertexShader;
        std::array<std::uint8_t, 0x7AC - 0x798> Unknown798; ///< Unmapped bytes before Lights.
        /// Enabled slots, each pointing at a Light or zero.
        /// @note LightEnable writes the active record at 0x26B2E6 and clears it at 0x26B337.
        std::array<Address, 8> Lights;
        std::array<std::uint8_t, 0x948 - 0x7CC> Unknown7CC; ///< Unmapped bytes before DepthScale.
        /// Scale from normalized depth to the depth surface's range.
        ///
        /// @note D3DDevice_SetRenderTarget keeps the shape used by viewport, scissor and surface state. The table
        ///       at 0x26D4AC, read through 0x26A4F9, gives 65535 for 16-bit depth and 16777215 for 24-bit depth.
        float DepthScale;
        /// Depth row stride in bytes.
        ///
        /// @note The depth buffer's pitch, which NV097_SET_SURFACE_PITCH takes in its high half (0x26A507,
        ///       0x26A5A7).
        std::uint32_t DepthPitch;
        std::array<std::uint8_t, 0x4> Unknown950; ///< Unmapped bytes before TargetWidth.
        /// Logical width of the bound target in pixels.
        ///
        /// @note Multisampling halves the target dimensions at 0x26F0A1. D3DDevice_SetScissors uses the
        ///       dimensions for the surface clip at 0x26B8E8.
        std::uint32_t TargetWidth;
        /// Logical height in pixels after accounting for sample scaling.
        ///
        /// @note D3D_UpdateTargetShape sets the dimensions at 0x26F08F to 0x26F0A7.
        std::uint32_t TargetHeight;
        /// Horizontal samples per logical pixel of the current target.
        ///
        /// @note The dimensions in samples per pixel are set at 0x26F08F. D3DDevice_SetViewport scales the
        ///       viewport by them at 0x26AD01 and 0x26AD55.
        float SampleScaleX;
        /// Vertical samples per logical pixel of the current target.
        ///
        /// @note D3DDevice_SetViewport applies this scale at 0x26AD55.
        float SampleScaleY;
        std::array<std::uint8_t, 0x96C - 0x964> Unknown964; ///< Unmapped bytes before BackBufferScaleX.
        /// Horizontal sample scale to restore when binding the back buffer.
        ///
        /// @note How many samples a pixel of the back buffer spans across and down, which D3D_UpdateTargetShape
        ///       makes the sample scale while the back buffer is the render target (0x26EE9B, 0x26EEA1 to
        ///       0x26F099).
        float BackBufferScaleX;
        /// Vertical sample scale to restore when binding the back buffer.
        ///
        /// @note D3D_UpdateTargetShape restores the scales at 0x26EEA1 to 0x26F099.
        float BackBufferScaleY;
        std::array<std::uint8_t, 0xBC8 - 0x974> Unknown974; ///< Unmapped bytes before UPVertexWords.
        /// Number of 32-bit words in one packed inline vertex.
        ///
        /// @note CDevice_SetStateUP derives the word count, initial input offset and ordered copy spans from the
        ///       shader inputs (0x270C70 to 0x270D31). D3DDevice_DrawVerticesUP adds the title's stride to UPSkip
        ///       for the last span's byte adjustment (0x269CF0 to 0x269D0D).
        std::uint32_t UPVertexWords;
        std::uint32_t UPOffset;                             ///< Offset in bytes to the first input in the caller's vertex.
        std::int32_t UPSkip;                                ///< Adjustment added to the source stride to reach the next vertex from the last run.
        std::array<UPSpan, UPSpan::Limit> UPSpans;          ///< Runs to copy in shader input order.
        std::uint32_t UPSpanCount;                          ///< Number of valid entries in UPSpans.
        std::array<std::uint8_t, 0xF88 - 0xC58> UnknownC58; ///< Unmapped bytes before Textures.
        /// Texture bound at each stage, zero where unbound.
        ///
        /// @note D3DDevice_SetTexture reads and replaces the stage's address at
        ///       0x26B380 and 0x26B3B7 in the USA release, 0x26B3A0 and 0x26B3D7 in Europe.
        std::array<Address, 4> Textures;
        std::array<std::uint8_t, 0x1A04 - 0xF98> UnknownF98; ///< Unmapped bytes before RenderTarget.
        /// Bound color surface.
        ///
        /// @note D3DDevice_GetRenderTarget2 returns this surface at 0x26AA65.
        Address RenderTarget;
        /// Bound depth and stencil surface, zero when detached.
        ///
        /// @note D3DDevice_GetDepthStencilSurface2 reads it at 0x26AAA5.
        Address DepthStencil;
        /// Cached NV097_SET_SURFACE_FORMAT for the bound pair.
        ///
        /// @note D3DDevice_SetRenderTarget stores the computed format here at 0x26A6FA.
        std::uint32_t SurfaceFormat;
        std::array<std::uint8_t, 0x4> Unknown1A10; ///< Unmapped bytes before BackBuffer.
        /// Surface rendered for the next presentation.
        ///
        /// @note The back buffer and the front buffer (XDK 5849 D3DDevice_GetBackBuffer2).
        Address BackBuffer;
        Address FrontBuffer;                       ///< Front surface exposed by XDK 5849 D3DDevice_GetBackBuffer2.
        std::array<std::uint8_t, 0x4> Unknown1A1C; ///< Unmapped bytes before AutoDepth.
        /// Depth surface allocated at device creation.
        ///
        /// @note The depth buffer the device made for the title (XDK 5849 D3D_InitDefaultState).
        Address AutoDepth;
        std::array<std::uint8_t, 0x1DB8 - 0x1A24> Unknown1A24; ///< Unmapped bytes before VerticalBlankCallback.

        /// Address of the optional display callback.
        ///
        /// @note The library's GPU miniport sits in the device at 0x1C28, its register base first
        ///       (D3DDevice_Swap's mode change 0x277146). These are the fields its vertical blank interrupt keeps
        ///       (0x273C40), which the title reads.
        /// @note The interrupt passes D3DVBLANKDATA to this callback at 0x273D0E to 0x273D35. BLACK never calls
        ///       D3DDevice_SetVerticalBlankCallback (0xC0FA0).
        Address VerticalBlankCallback;
        /// Notification event waking threads waiting for a display interval.
        ///
        /// @note Created signalled at 0x272F87 and set on each vertical blank at 0x273D08.
        ///       D3DDevice_BlockUntilVerticalBlank (0xC0FB0) resets the event and waits on it.
        KernelEvent VerticalBlankEvent;
        /// Second notification event in the GPU miniport.
        ///
        /// @note The miniport initializes this event in the signalled state at 0x272F73.
        KernelEvent MiniportEvent;
        std::array<std::uint8_t, 0x1DE4 - 0x1DDC> Unknown1DDC; ///< Unmapped bytes before FlipCount.
        /// Number of swaps shown.
        ///
        /// @note Swaps shown, which D3DVBLANKDATA reports (0x273D1E).
        std::uint32_t FlipCount;
        /// Display intervals counted by the miniport.
        ///
        /// @note Vertical blanks so far (0x273C66 to 0x273C73), which D3DDevice_GetDisplayFieldStatus returns
        ///       (0x26B615).
        std::uint32_t VerticalBlankCount;
        std::array<std::uint8_t, 0x1E04 - 0x1DEC> Unknown1DEC; ///< Unmapped bytes before GammaRamps.
        /// Per-channel display mappings indexed by swap parity.
        ///
        /// @note D3DDevice_SetGammaRamp, inlined at 0x17643F, compares the new ramp to the current one. If they
        ///       differ, it copies the new ramp to the slot for this swap, selects that slot and marks it
        ///       pending. The interrupt applies it when the swap appears (0x273BC1 to 0x273BEF). The miniport
        ///       initializes both ramps to identity (0x27315A, 0x273223).
        std::array<GammaRamp, 2> GammaRamps;
        std::array<std::uint32_t, 2> GammaRampPending;         ///< Nonzero for each ramp awaiting the display of its swap.
        std::uint32_t CurrentGammaRamp;                        ///< Index of the ramp the title compares against when setting a new mapping.
        std::array<std::uint8_t, 0x2478 - 0x2410> Unknown2410; ///< Unmapped bytes before SwapCount.
        /// Count of completed swaps reported to the title.
        ///
        /// @note Swaps so far, which D3DDevice_Swap counts and returns (0x277400, 0x277479).
        std::uint32_t SwapCount;
        std::array<std::uint8_t, Size - 0x247C> Unknown247C; ///< Unmapped tail of the Device record.
    };

    static_assert(offsetof(Device, PushBase) == 0x24);
    static_assert(offsetof(Device, Time) == 0x2C);
    static_assert(offsetof(Device, GPUTime) == 0x30);
    static_assert(offsetof(Device, IndexBase) == 0x1C);
    static_assert(offsetof(Device, VertexShader) == 0x794);
    static_assert(offsetof(Device, Lights) == 0x7AC);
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

    /// D3DPRESENT_PARAMETERS passed to Direct3D_CreateDevice.
    ///
    /// @note BLACK fills this structure at 0x2B610 and copies 0x11 dwords at 0x2B61E.
    struct PresentParameters
    {
        std::uint32_t BackBufferWidth;        ///< Requested width in pixels, with zero selecting 640.
        std::uint32_t BackBufferHeight;       ///< Requested height in pixels, with zero selecting 480.
        std::uint32_t BackBufferFormat;       ///< D3DFORMAT used to allocate the color surfaces.
        std::uint32_t BackBufferCount;        ///< Requested buffer count, although the replacement draws into one back buffer.
        std::uint32_t MultiSampleType;        ///< Requested sample pattern, currently rendered with one sample per pixel.
        std::uint32_t SwapEffect;             ///< Requested presentation and buffer reuse policy.
        Address DeviceWindow;                 ///< Title's window handle slot, unused on the console.
        std::uint32_t Windowed;               ///< Windowed presentation flag, unused for the console display.
        std::uint32_t EnableAutoDepthStencil; ///< Nonzero to allocate a matching depth surface during creation.
        std::uint32_t AutoDepthStencilFormat; ///< D3DFORMAT for the optional depth and stencil allocation.
        std::uint32_t Flags;                  ///< Presentation options supplied with the buffer description.
        /// Requested fullscreen refresh frequency, independent of the replacement's clock.
        std::uint32_t FullScreenRefreshRateInHz;
        std::uint32_t FullScreenPresentationInterval; ///< Initial D3DRS_PRESENTATIONINTERVAL used for swap pacing.
        std::array<Address, 3> BufferSurfaces;        ///< Optional caller-supplied frame buffer addresses.
        Address DepthStencilSurface;                  ///< Optional caller-supplied depth surface address.
    };

    static_assert(offsetof(PresentParameters, EnableAutoDepthStencil) == 0x20);
    static_assert(offsetof(PresentParameters, BufferSurfaces) == 0x34);
    static_assert(sizeof(PresentParameters) == 0x44);

    /// D3DSurface combines the D3DResource header, pixel format and size, and a link to the owning texture.
    struct Surface
    {
        /// Reference counts and resource type packed into one word.
        ///
        /// @note The title's references in bits 0 to 15, the type in 16 to 18, the device's own references in 19
        ///       to 22 (D3DDevice_GetRenderTarget2 0x26AA71 to 0x26AA91).
        std::uint32_t Common;
        /// The physical address of the pixels.
        std::uint32_t Data;
        std::uint32_t Lock; ///< Last device time using these pixels, kept on the parent for texture levels.
        /// NV2A format encoding the DMA context, dimensions, D3DFORMAT in bits 8 to 15 and mip levels. Swizzled
        /// surfaces store log2 width in bits 20 to 23 and log2 height in 24 to 27.
        std::uint32_t Format;
        /// Linear width minus one in bits 0 to 11, height minus one in 12 to 23 and pitch / 64 minus one in 24 to
        /// 31. Zero for swizzled surfaces, whose shape is in Format.
        std::uint32_t Size;
        Address Parent; ///< Owning texture address, zero for a standalone surface.

        static constexpr std::uint32_t TypeMask = 0x00070000;            ///< Resource kind bits in Common.
        static constexpr std::uint32_t TypeSurface = 0x00050000;         ///< Resource kind identifying a D3DSurface.
        static constexpr std::uint32_t DeviceReference = 0x00080000;     ///< Increment for one internal reference in Common.
        static constexpr std::uint32_t DeviceReferenceMask = 0x00780000; ///< Bits holding the internal reference count.
        /// Identifies a frame buffer retained by the library across target changes.
        ///
        /// @note Device initialization gives its depth buffer one reference and this flag, 0x1050001 (0x272E07),
        ///       so that it survives a change of bound depth buffer.
        static constexpr std::uint32_t CreatedByLibrary = 0x01000000;
    };

    static_assert(offsetof(Surface, Parent) == 0x14);
    static_assert(sizeof(Surface) == 0x18);

    /// D3DTexture shares the D3DResource header and pixel layout of Surface and sets the type bits of Common to
    /// TypeTexture.
    struct Texture
    {
        std::uint32_t Common; ///< Reference counts and type bits shared with the surface header.
        /// The physical address of the texels.
        std::uint32_t Data;
        std::uint32_t Lock;   ///< Last device time using the texture or any of its surfaces.
        std::uint32_t Format; ///< NV2A format, dimensions, mip levels and swizzled size as in Surface.
        std::uint32_t Size;   ///< Packed linear dimensions and pitch, zero for a swizzled texture.

        static constexpr std::uint32_t TypeTexture = 0x00040000; ///< Resource kind identifying a D3DTexture in Common.
    };

    static_assert(sizeof(Texture) == 0x14);
}
