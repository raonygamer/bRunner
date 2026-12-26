#include <runner/d3d/Device.hpp>

#include "d3d/VertexPacking.hpp"
#include <runner/Log.hpp>
#include <runner/d3d/Symbols.hpp>
#include <runner/nv2a/KelvinMethods.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <optional>
#include <span>
#include <thread>
#include <utility>

namespace runner::d3d
{
    /// XDK device constants, surface decoding and register-preserving calls into the library.
    namespace
    {
        /// HRESULT indicating successful device creation.
        constexpr std::uint32_t OK = 0;
        /// HRESULT for invalid parameters or an already created device.
        constexpr std::uint32_t InvalidCall = 0x8876086C;
        /// HRESULT when the kernel cannot allocate device storage.
        constexpr std::uint32_t OutOfMemory = 0x8007000E;

        /// Contiguous memory is mapped at 0x80000000 plus its physical address.
        constexpr bjit::guest::Address PhysicalWindow = 0x80000000;
        /// Rows of render targets start at multiples of 64 bytes.
        constexpr std::uint32_t PitchAlignment = 64;
        /// Linear 2D surface with one level in DMA context A. The format occupies bits 8 to 15.
        constexpr std::uint32_t SurfaceFormatBits = 0x00010021;
        /// Bytes reserved for the GPU time and adjacent library data.
        constexpr std::uint32_t GPUTimeBlock = 0x60;
        /// D3DCREATE_PUREDEVICE bit retained in the device flags.
        ///
        /// @note Direct3D_CreateDevice masks BehaviorFlags at 0x26C656 to 0x26C672.
        constexpr std::uint32_t PureDevice = 0x10;

        /// Converts the presentation interval into a display wait.
        ///
        /// D3DPRESENT_INTERVAL_ONE, TWO, THREE and FOUR are the bits 1, 2, 4 and 8. D3DPRESENT_INTERVAL_IMMEDIATE
        /// (0x80000000) may join them so a frame already past its blank can go straight to the display.
        ///
        /// @param interval D3DRS_PRESENTATIONINTERVAL read at swap time.
        /// @return Blanks per frame, zero for immediate alone and one for the default or unrecognized
        ///         combinations.
        std::uint32_t VerticalBlanksOf(std::uint32_t interval)
        {
            constexpr std::uint32_t Immediate = 0x80000000;
            switch (interval & ~Immediate)
            {
            case 0:
                return interval & Immediate ? 0 : 1;
            case 2:
                return 2;
            case 4:
                return 3;
            case 8:
                return 4;
            default:
                return 1;
            }
        }

        /// Flags used when the caller passes zero to Swap.
        ///
        /// @note D3DSWAP_DEFAULT combines D3DSWAP_COPY and D3DSWAP_FINISH at 0x2773CA.
        constexpr std::uint32_t SwapDefault = 0x5;
        /// Flag that closes the frame and shows the back buffer.
        ///
        /// @note D3DDevice_Swap handles D3DSWAP_FINISH at 0x277415 to 0x27744B.
        constexpr std::uint32_t SwapFinish = 0x4;

        /// Encodes a single-value method of the 3D class.
        ///
        /// @param method Byte offset of the NV2A method.
        /// @return Push header for subchannel zero.
        constexpr std::uint32_t MethodHeader(std::uint32_t method)
        {
            return 0x00040000 | method;
        }

        /// Determines whether to set the floating-point depth control bit.
        ///
        /// @param format Depth surface format.
        /// @return True for F16 and F24S8 in either memory layout.
        bool IsFloatDepth(Format format)
        {
            return format == Format::F24S8 || format == Format::F16 || format == Format::LIN_F24S8 || format == Format::LIN_F16;
        }

        /// Calls an XDK routine without changing the caller's registers on return.
        /// @param frame The active replacement's guest frame.
        /// @param function The library routine to run.
        /// @param registers Its register arguments, each register specified once.
        /// @param arguments Its stack arguments, first argument first.
        /// @return EAX on return, or nothing if the guest stopped or unwound.
        std::optional<std::uint32_t> CallWithRegisters(bjit::guest::CallFrame& frame, bjit::guest::Address function, std::initializer_list<bjit::guest::RegisterValue> registers, std::initializer_list<std::uint32_t> arguments = {})
        {
            using bjit::guest::Register;
            // Call restores everything except its two result registers to the values
            // at entry, including any arguments we put there before the call.
            auto& eax = frame.GetRegister(Register::EAX);
            auto& edx = frame.GetRegister(Register::EDX);
            const std::uint32_t savedEAX = eax;
            const std::uint32_t savedEDX = edx;
            std::array<std::uint32_t, 8> saved;
            for (const auto& [reg, value] : registers)
            {
                saved[static_cast<std::size_t>(reg)] = std::exchange(frame.GetRegister(reg), value);
            }
            const bjit::guest::CallResult result = frame.Call(function, std::span(arguments.begin(), arguments.size()));
            if (result.Status != bjit::guest::CallStatus::Returned)
            {
                return std::nullopt;
            }
            for (const auto& argument : registers)
            {
                frame.GetRegister(argument.Register) = saved[static_cast<std::size_t>(argument.Register)];
            }
            eax = savedEAX;
            edx = savedEDX;
            return result.EAX;
        }

        /// Dimensions and byte stride decoded from an XDK surface.
        struct SurfaceShape
        {
            std::uint32_t Width;  ///< Pixels across a row.
            std::uint32_t Height; ///< Rows of pixels.
            std::uint32_t Pitch;  ///< Bytes between successive rows.
        };

        /// Decodes a linear surface's packed size or a swizzled surface's power-of-two dimensions.
        ///
        /// @param surface Title's surface header.
        /// @return Pixel extent and pitch, using tightly packed rows for a swizzled level.
        SurfaceShape ShapeOf(const layout::Surface& surface)
        {
            if (surface.Size == 0)
            {
                // A swizzled surface, such as a level of a swizzled texture: rows are as
                // wide as the surface.
                const std::uint32_t width = 1u << (surface.Format >> 20 & 0xF);
                const std::uint32_t height = 1u << (surface.Format >> 24 & 0xF);
                return { width, height, width * BytesPerPixel(static_cast<Format>(surface.Format >> 8 & 0xFF)) };
            }
            return {
                (surface.Size & 0xFFF) + 1,
                (surface.Size >> 12 & 0xFFF) + 1,
                ((surface.Size >> 24) + 1) * PitchAlignment,
            };
        }
    }

    Device::Device(bkrnl::Kernel& guestKernel, nv2a::GPUThread& gpuThread, bool pacing) :
        kernel(guestKernel),
        gpu(gpuThread),
        push(guestKernel, gpuThread),
        paced(pacing),
        verticalBlank(guestKernel)
    {
    }

    Device::~Device()
    {
        for (const bjit::guest::Address surface : surfaces)
        {
            DestroySurface(surface);
        }
        if (gpuTime)
        {
            kernel.FreePool(gpuTime);
        }
    }

    std::uint32_t Device::Create(bjit::guest::Address presentParameters, std::uint32_t behaviorFlags, bjit::guest::Address returnedDevice)
    {
        if (returnedDevice)
        {
            bjit::guest::Store<std::uint32_t>(returnedDevice, 0);
        }
        if (created || !presentParameters)
        {
            return InvalidCall;
        }
        const auto parameters = bjit::guest::Load<layout::PresentParameters>(presentParameters);
        const auto backFormat = static_cast<Format>(parameters.BackBufferFormat);
        const auto depthFormat = static_cast<Format>(parameters.AutoDepthStencilFormat);
        const std::uint32_t width = parameters.BackBufferWidth ? parameters.BackBufferWidth : 640;
        const std::uint32_t height = parameters.BackBufferHeight ? parameters.BackBufferHeight : 480;
        LogLine("d3d: device {}x{}, format {:#x}, {} back buffers, multisample {:#x}, depth {:#x}, flags {:#x}, interval {:#x}", width, height, parameters.BackBufferFormat, parameters.BackBufferCount, parameters.MultiSampleType, parameters.EnableAutoDepthStencil ? parameters.AutoDepthStencilFormat : 0, parameters.Flags, parameters.FullScreenPresentationInterval);
        if (ColorSurfaceFormat(backFormat) == nv2a::ColorFormat::None || (parameters.EnableAutoDepthStencil && ZetaSurfaceFormat(depthFormat) == nv2a::ZetaFormat::None))
        {
            return InvalidCall;
        }

        std::memset(&GetState(), 0, sizeof(layout::Device));
        layout::Device& device = GetState();
        bjit::guest::Store<bjit::guest::Address>(layout::Device::InstancePointer, layout::Device::Instance);
        device.Flags = behaviorFlags & PureDevice;
        device.VertexShader = layout::Device::FVFShader;

        std::uint32_t pushBufferSize = bjit::guest::Load<std::uint32_t>(layout::Settings::PushBufferSize);
        if (!pushBufferSize)
        {
            pushBufferSize = layout::Settings::DefaultPushBufferSize;
            bjit::guest::Store(layout::Settings::PushBufferSize, pushBufferSize);
        }
        gpuTime = kernel.AllocatePool(GPUTimeBlock);
        if (!gpuTime || !push.Allocate(pushBufferSize))
        {
            return OutOfMemory;
        }
        std::memset(bjit::guest::ToPointer<void>(gpuTime), 0, GPUTimeBlock);
        bjit::guest::WriteMarks::Note(gpuTime, GPUTimeBlock);
        device.GPUTime = gpuTime;
        device.Push = push.GetBase();
        device.PushThreshold = push.GetThreshold();
        device.PushBase = push.GetBase();
        device.PushLimit = push.GetLimit();

        // A front buffer and the back buffers; the first back buffer is drawn into first.
        const bjit::guest::Address front = CreateSurface(width, height, backFormat);
        const bjit::guest::Address back = CreateSurface(width, height, backFormat);
        const bjit::guest::Address depth = parameters.EnableAutoDepthStencil ? CreateSurface(width, height, depthFormat) : 0;
        if (!front || !back || (parameters.EnableAutoDepthStencil && !depth))
        {
            return OutOfMemory;
        }
        device.FrontBuffer = front;
        device.BackBuffer = back;
        device.RenderTarget = back;
        device.AutoDepth = depth;
        device.DepthStencil = depth;
        // The render target's shape, as D3DDevice_SetRenderTarget keeps it. The NV2A layer
        // renders each pixel once, so there is no multisampling to scale for.
        device.TargetWidth = width;
        device.TargetHeight = height;
        device.SampleScaleX = 1.0f;
        device.SampleScaleY = 1.0f;
        device.BackBufferScaleX = 1.0f;
        device.BackBufferScaleY = 1.0f;
        // Both gamma ramps start as identities, as the miniport makes them (0x273223).
        for (layout::GammaRamp& ramp : device.GammaRamps)
        {
            for (std::uint32_t entry = 0; entry < layout::GammaRamp::Entries; entry++)
            {
                ramp.Red[entry] = ramp.Green[entry] = ramp.Blue[entry] = static_cast<std::uint8_t>(entry);
            }
        }
        if (depth)
        {
            const nv2a::ZetaSurface zeta = ZetaSurface(depth);
            device.DepthScale = zeta.Format == nv2a::ZetaFormat::Z16 ? 65535.0f : 16777215.0f;
            device.DepthPitch = zeta.Memory.Pitch;
        }
        // The render target and the depth buffer each hold a device reference, which
        // D3DDevice_SetRenderTarget gives back when it sets others (0x26A4B6).
        for (const bjit::guest::Address bound : { back, depth })
        {
            if (bound)
            {
                bjit::guest::Store(bound, bjit::guest::Load<std::uint32_t>(bound) + layout::Surface::DeviceReference);
            }
        }

        const nv2a::ColorSurface backSurface = ColorSurface(back);
        gpu.SetBackBuffer(backSurface.Memory.Address, { backSurface.Memory.Width, backSurface.Memory.Height });
        gpu.SetSurfaces(backSurface, ZetaSurface(depth));
        InitializeEvents();
        // D3DPRESENT_INTERVAL_DEFAULT is one vertical blank.
        // The swaps read it from the render state, which the title may change.
        bjit::guest::Store(layout::RenderState::PresentationInterval, parameters.FullScreenPresentationInterval);
        created = true;
        verticalBlank.StartClock(VerticalBlank::ConsolePeriod);
        if (returnedDevice)
        {
            bjit::guest::Store<bjit::guest::Address>(returnedDevice, layout::Device::Instance);
        }
        return OK;
    }

    bjit::guest::Address Device::MakeSpace(std::uint32_t bytes)
    {
        layout::Device& device = GetState();
        device.Push = push.MakeSpace(device.Push, bytes);
        device.PushThreshold = push.GetThreshold();
        device.PushBase = push.GetBase();
        device.PushLimit = push.GetLimit();
        CompleteWork();
        return device.Push;
    }

    void Device::KickOff()
    {
        push.Execute(GetState().Push);
        CompleteWork();
    }

    void Device::MarkPass(render::PassObserver& observer, std::span<const std::byte> data)
    {
        if (!created)
            return;
        push.Execute(GetState().Push);
        gpu.MarkPass(observer, data);
    }

    void Device::SetInterface(bool drawing)
    {
        if (!created)
        {
            return;
        }
        push.Execute(GetState().Push);
        gpu.SetInterface(drawing);
    }

    void Device::RepeatFrame()
    {
        if (!created)
        {
            return;
        }
        push.Execute(GetState().Push);
        gpu.RepeatFrame();
    }

    std::uint32_t Device::CreateNativeImage(render::Extent size)
    {
        if (!created || size.Width == 0 || size.Height == 0)
        {
            return 0;
        }
        const std::uint32_t image = nextNativeImage++;
        gpu.CreateNativeImage(image, size);
        return image;
    }

    void Device::UpdateNativeImage(std::uint32_t image, std::span<const std::byte> texels, std::uint32_t rowPitch)
    {
        if (created)
        {
            gpu.UpdateNativeImage(image, texels, rowPitch);
        }
    }

    void Device::DestroyNativeImage(std::uint32_t image)
    {
        if (created)
        {
            gpu.DestroyNativeImage(image);
        }
    }

    void Device::DrawNative(std::uint32_t image, std::span<const nv2a::NativeVertex> vertices, nv2a::NativeClip clip, nv2a::NativeDepth depthMode)
    {
        if (!created)
        {
            return;
        }
        push.Execute(GetState().Push);
        gpu.DrawNative(image, vertices, clip, depthMode);
    }

    void Device::BlockOnTime(std::uint32_t time)
    {
        KickOff();
        gpu.WaitFor(time);
    }

    void Device::DrawVertices(std::uint32_t primitive, std::uint32_t start, std::uint32_t count)
    {
        push.Execute(GetState().Push);
        gpu.DrawArrays(static_cast<nv2a::Primitive>(primitive), start, count);
    }

    void Device::DrawIndexedVertices(bjit::guest::CallFrame& frame, std::uint32_t primitive, std::uint32_t count, bjit::guest::Address indices)
    {
        push.Execute(GetState().Push);
        if (indices && count)
        {
            gpu.DrawElements(static_cast<nv2a::Primitive>(primitive), std::span(bjit::guest::ToPointer<const std::uint16_t>(indices), count));
        }
        FinishDraw(frame);
    }

    void Device::DrawVerticesUP(bjit::guest::CallFrame& frame, std::uint32_t primitive, std::uint32_t count, bjit::guest::Address vertices, std::uint32_t stride)
    {
        layout::Device& device = GetState();
        push.Execute(device.Push);
        const std::uint32_t spans = std::min(device.UPSpanCount, layout::UPSpan::Limit);
        std::uint32_t words = 0;
        for (std::uint32_t span = 0; span < spans; span++)
        {
            words += device.UPSpans[span].Words;
        }
        if (vertices && count && words)
        {
            device.UPSpans[spans - 1].Skip = device.UPSkip + static_cast<std::int32_t>(stride);
            const auto* source = bjit::guest::ToPointer<const std::byte>(vertices + device.UPOffset);
            const std::size_t bytes = std::size_t{ count } * words * 4;
            if (spans == 1 && device.UPSpans[0].Skip == 0)
            {
                // The title's vertices are packed already.
                gpu.DrawInline(static_cast<nv2a::Primitive>(primitive), std::span(source, bytes));
            }
            else
            {
                packedVertices.resize(bytes / 4);
                PackVertices(std::span(device.UPSpans).first(spans), count, source, reinterpret_cast<std::byte*>(packedVertices.data()));
                gpu.DrawInline(static_cast<nv2a::Primitive>(primitive), std::as_bytes(std::span(packedVertices)));
            }
        }
        FinishDraw(frame);
    }

    void Device::FinishDraw(bjit::guest::CallFrame& frame)
    {
        layout::Device& device = GetState();
        const std::uint32_t flags = device.Flags;
        device.Flags = flags & ~(layout::Device::Drawing | layout::Device::FenceAfterDraw);
        if (flags & layout::Device::FenceAfterDraw)
        {
            static_cast<void>(CallWithRegisters(frame, symbols::D3D_SetFence, {}, { 1 }));
        }
    }

    void Device::LimitFrames()
    {
        using Clock = std::chrono::steady_clock;
        const std::uint32_t limit = frameLimit.load(std::memory_order_relaxed);
        const std::uint32_t budget = frameBudget.load(std::memory_order_relaxed);
        const Clock::time_point now = Clock::now();
        std::chrono::nanoseconds period(limit ? 1'000'000'000ull / limit : 0);
        // The GPU time of recent frames, stretched so that the GPU idles for the rest; none until measured.
        if (budget)
        {
            period = std::max(period, gpu.GetFrameTime() * 100 / budget);
        }
        if (period.count() == 0)
        {
            nextSwap = now;
            return;
        }
        nextSwap += period;
        // After a stall, such as a load, from now rather than catching up.
        if (nextSwap < now - period)
        {
            nextSwap = now;
        }
        // Sleeps to the time. Where a sleep wakes late by about the same each time, as on
        // Linux by its timer slack, the frames keep their spacing, the schedule being
        // absolute; no core is spent waiting.
        std::this_thread::sleep_until(nextSwap);
    }

    void Device::WaitToSwap()
    {
        while (held.load())
        {
            held.wait(true);
        }
        LimitFrames();
        const std::uint32_t blanks = created && paced ? VerticalBlanksOf(bjit::guest::Load<std::uint32_t>(layout::RenderState::PresentationInterval)) : 0;
        if (blanks)
        {
            verticalBlank.WaitPast(shownAt + blanks - 1);
        }
    }

    std::uint32_t Device::Swap(std::uint32_t flags)
    {
        layout::Device& device = GetState();
        if (!flags)
        {
            flags = SwapDefault;
        }
        KickOff();
        if (flags & SwapFinish)
        {
            // The vertical blank that shows the swap loads the ramp the title set for it
            // (0x273BC1 to 0x273BEF).
            const std::uint32_t parity = device.SwapCount & 1;
            if (device.GammaRampPending[parity])
            {
                const layout::GammaRamp& ramp = device.GammaRamps[parity];
                gpu.SetGammaRamp(ramp.Red, ramp.Green, ramp.Blue);
                device.GammaRampPending[parity] = 0;
            }
            // One back buffer, drawn into again once shown: the renderer has copied it by then.
            gpu.Present(ColorSurface(device.BackBuffer));
            device.SwapCount++;
            device.FlipCount = device.SwapCount;
            shownAt = verticalBlank.GetCount();
            // The state the frame's end pushed must be pushed again (0x277456).
            bjit::guest::Store(layout::Device::DirtyFlags, bjit::guest::Load<std::uint32_t>(layout::Device::DirtyFlags) | layout::Device::DirtyAfterSwap);
        }
        swaps.fetch_add(1, std::memory_order_relaxed);
        return device.SwapCount;
    }

    void Device::CompleteWork()
    {
        gpu.Reach(gpuTime, GetState().Time);
    }

    bjit::guest::Address Device::CreateSurface(std::uint32_t width, std::uint32_t height, Format format)
    {
        const std::uint32_t pitch = (width * BytesPerPixel(format) + PitchAlignment - 1) / PitchAlignment * PitchAlignment;
        const bjit::guest::Address data = kernel.AllocateContiguous(pitch * height);
        const bjit::guest::Address header = kernel.AllocatePool(sizeof(layout::Surface));
        if (!data || !header)
        {
            if (data)
            {
                kernel.FreeContiguous(data);
            }
            if (header)
            {
                kernel.FreePool(header);
            }
            return 0;
        }
        const layout::Surface surface{
            .Common = layout::Surface::CreatedByLibrary | layout::Surface::TypeSurface | 1,
            .Data = data - PhysicalWindow,
            .Lock = 0,
            .Format = SurfaceFormatBits | static_cast<std::uint32_t>(LinearFormat(format)) << 8,
            .Size = (width - 1) | (height - 1) << 12 | (pitch / PitchAlignment - 1) << 24,
            .Parent = 0,
        };
        bjit::guest::Store(header, surface);
        surfaces.push_back(header);
        return header;
    }

    void Device::DestroySurface(bjit::guest::Address header)
    {
        const auto surface = bjit::guest::Load<layout::Surface>(header);
        kernel.FreeContiguous(surface.Data + PhysicalWindow);
        kernel.FreePool(header);
    }

    void Device::InitializeEvents()
    {
        for (const std::size_t offset : { offsetof(layout::Device, VerticalBlankEvent), offsetof(layout::Device, MiniportEvent) })
        {
            const bjit::guest::Address event = layout::Device::Instance + static_cast<bjit::guest::Address>(offset);
            // An empty wait list points at itself.
            const bjit::guest::Address list = event + offsetof(layout::KernelEvent, WaitListFlink);
            bjit::guest::Store(event, layout::KernelEvent{
                                          .Type = layout::KernelEvent::NotificationEvent,
                                          .Absolute = 0,
                                          .Size = sizeof(layout::KernelEvent) / 4,
                                          .Inserted = 0,
                                          .SignalState = 1,
                                          .WaitListFlink = list,
                                          .WaitListBlink = list,
                                      });
        }
    }

    void Device::SetRenderTarget(bjit::guest::CallFrame& frame, bjit::guest::Address target, bjit::guest::Address depth)
    {
        using bjit::guest::Register;
        layout::Device& device = GetState();
        if (!target)
        {
            target = device.RenderTarget;
        }
        // What the title drew before goes to the surfaces it drew into.
        KickOff();

        // In the library's order (0x26A443 to 0x26A4EB): the new target's reference first, so
        // that setting the same target again does not destroy it.
        AddInternalReference(target);
        ReleaseInternalReference(frame, device.RenderTarget);
        device.RenderTarget = target;
        ReleaseInternalReference(frame, device.DepthStencil);
        device.DepthStencil = depth;
        if (depth)
        {
            AddInternalReference(depth);
            const bjit::guest::Address depthScale = layout::Device::Instance + offsetof(layout::Device, DepthScale);
            if (!CallWithRegisters(frame, symbols::D3D_StoreDepthScale, { { Register::ECX, depth }, { Register::EAX, depthScale } }))
            {
                return;
            }
            const std::optional<std::uint32_t> pitch = CallWithRegisters(frame, symbols::D3D_SurfacePitch, { { Register::ESI, depth } });
            if (!pitch)
            {
                return;
            }
            device.DepthPitch = *pitch;
        }
        PushSurfaceState(target, depth);
        const std::optional<std::uint32_t> format = CallWithRegisters(frame, symbols::D3D_SurfaceFormat, { { Register::ECX, target }, { Register::ESI, depth } });
        if (!format)
        {
            return;
        }
        device.SurfaceFormat = *format;
        // The shape the viewport and scissors read, and the viewport reset to the whole target.
        if (!CallWithRegisters(frame, symbols::D3D_UpdateTargetShape, { { Register::EAX, layout::Device::Instance } }, { layout::Viewport::WholeTarget }))
        {
            return;
        }
        if (!CallWithRegisters(frame, symbols::D3DDevice_SetRenderState_Dxt1NoiseEnable, {}, { bjit::guest::Load<std::uint32_t>(layout::RenderState::Dxt1NoiseEnable) }))
        {
            return;
        }
        gpu.SetSurfaces(ColorSurface(target), ZetaSurface(depth));
    }

    void Device::AddInternalReference(bjit::guest::Address resource)
    {
        const std::uint32_t common = bjit::guest::Load<std::uint32_t>(resource);
        const auto parent = bjit::guest::Load<bjit::guest::Address>(resource + offsetof(layout::Surface, Parent));
        if ((common & layout::Surface::DeviceReferenceMask) == 0 && (common & layout::Surface::TypeMask) == layout::Surface::TypeSurface && parent)
        {
            bjit::guest::Store(parent, bjit::guest::Load<std::uint32_t>(parent) + layout::Surface::DeviceReference);
        }
        bjit::guest::Store(resource, common + layout::Surface::DeviceReference);
    }

    void Device::ReleaseInternalReference(bjit::guest::CallFrame& frame, bjit::guest::Address resource)
    {
        if (!resource)
        {
            return;
        }
        // A surface of a texture marks the texture (0x26A477 to 0x26A483).
        const auto parent = bjit::guest::Load<bjit::guest::Address>(resource + offsetof(layout::Surface, Parent));
        const bjit::guest::Address owner = parent ? parent : resource;
        bjit::guest::Store(owner + offsetof(layout::Surface, Lock), GetState().Time);
        CallWithRegisters(frame, symbols::D3D_InternalRelease, { { bjit::guest::Register::ESI, resource } });
    }

    void Device::PushSurfaceState(bjit::guest::Address target, bjit::guest::Address depth)
    {
        using namespace nv2a::kelvin;
        layout::Device& device = GetState();
        // 0x26A629 to 0x26A6BB.
        std::uint32_t control0 = Control0PerspectiveDepth | Control0StencilWrite;
        if (bjit::guest::Load<std::uint32_t>(layout::RenderState::YuvEnable))
        {
            control0 |= Control0ColorSpaceConvert;
        }
        const std::uint32_t zEnable = bjit::guest::Load<std::uint32_t>(layout::RenderState::ZEnable);
        if (zEnable == layout::RenderState::UseW)
        {
            control0 |= Control0WBuffer;
        }
        if (depth && IsFloatDepth(static_cast<Format>(bjit::guest::Load<layout::Surface>(depth).Format >> 8 & 0xFF)))
        {
            control0 |= Control0FloatDepth;
        }
        const bool stencil = bjit::guest::Load<std::uint32_t>(layout::RenderState::StencilEnable) != 0;
        Push({ MethodHeader(SetControl0), control0, MethodHeader(SetDepthTestEnable), zEnable != 0 && depth, MethodHeader(SetStencilTestEnable), stencil && depth });
        // 0x26A6C5 to 0x26A6EA.
        if ((device.Flags & layout::Device::FlipStallPending) && target == device.BackBuffer)
        {
            device.Flags &= ~layout::Device::FlipStallPending;
            Push({ MethodHeader(FlipStall), 0 });
        }
    }

    void Device::Push(std::initializer_list<std::uint32_t> words)
    {
        layout::Device& device = GetState();
        const auto bytes = static_cast<std::uint32_t>(words.size() * 4);
        if (device.Push >= device.PushThreshold)
        {
            MakeSpace(bytes);
        }
        for (const std::uint32_t word : words)
        {
            bjit::guest::Store(device.Push, word);
            device.Push += 4;
        }
    }

    nv2a::ColorSurface Device::ColorSurface(bjit::guest::Address header) const
    {
        if (!header)
        {
            return {};
        }
        const auto surface = bjit::guest::Load<layout::Surface>(header);
        const SurfaceShape shape = ShapeOf(surface);
        return {
            .Memory = { surface.Data + PhysicalWindow, shape.Pitch, shape.Width, shape.Height },
            .Format = ColorSurfaceFormat(static_cast<Format>(surface.Format >> 8 & 0xFF)),
        };
    }

    nv2a::ZetaSurface Device::ZetaSurface(bjit::guest::Address header) const
    {
        if (!header)
        {
            return {};
        }
        const auto surface = bjit::guest::Load<layout::Surface>(header);
        const SurfaceShape shape = ShapeOf(surface);
        return {
            .Memory = { surface.Data + PhysicalWindow, shape.Pitch, shape.Width, shape.Height },
            .Format = ZetaSurfaceFormat(static_cast<Format>(surface.Format >> 8 & 0xFF)),
        };
    }
}
