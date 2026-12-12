#include <runner/d3d/Device.hpp>

#include "Log.hpp"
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
    namespace
    {
        constexpr std::uint32_t OK = 0;
        constexpr std::uint32_t InvalidCall = 0x8876086C;
        constexpr std::uint32_t OutOfMemory = 0x8007000E;

        // Contiguous memory is mapped at 0x80000000 plus its physical address.
        constexpr bjit::guest::Address PhysicalWindow = 0x80000000;
        // Rows of render targets start at multiples of 64 bytes.
        constexpr std::uint32_t PitchAlignment = 64;
        // Linear 2D, one level, in DMA context A; the format goes in bits 8 to 15.
        constexpr std::uint32_t SurfaceFormatBits = 0x00010021;
        // The GPU's time, and what the library keeps beside it.
        constexpr std::uint32_t GPUTimeBlock = 0x60;
        constexpr std::uint32_t PureDevice = 0x10; // D3DCREATE_PUREDEVICE

        // D3DPRESENT_INTERVAL_ONE, TWO, THREE and FOUR are the bits 1, 2, 4 and 8, which
        // D3DPRESENT_INTERVAL_IMMEDIATE, 0x80000000, may join: then a frame late for its
        // vertical blank is shown at once, as a frame already past its blank is here. Default,
        // 0, is one blank. Returns the vertical blanks between frames shown, 0 for none.
        std::uint32_t verticalBlanksOf(std::uint32_t interval)
        {
            constexpr std::uint32_t immediate = 0x80000000;
            switch (interval & ~immediate)
            {
            case 0:
                return interval & immediate ? 0 : 1;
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

        // D3DSWAP_DEFAULT is D3DSWAP_COPY | D3DSWAP_FINISH (0x2773CA); D3DSWAP_FINISH ends the
        // frame and shows it (0x277415 to 0x27744B).
        constexpr std::uint32_t SwapDefault = 0x5;
        constexpr std::uint32_t SwapFinish = 0x4;

        // A method of the 3D class with one value, as the library pushes it: subchannel 0.
        constexpr std::uint32_t methodHeader(std::uint32_t method)
        {
            return 0x00040000 | method;
        }

        bool isFloatDepth(Format format)
        {
            return format == Format::F24S8 || format == Format::F16 || format == Format::LIN_F24S8 || format == Format::LIN_F16;
        }

        // Calls a library function that takes its arguments in registers, and gives the
        // caller back its registers as they were. Returns EAX, or nothing when the title did
        // not return from the call.
        std::optional<std::uint32_t> callWithRegisters(bjit::guest::CallFrame& frame, bjit::guest::Address function, std::initializer_list<std::pair<bjit::guest::Register, std::uint32_t>> registers, std::initializer_list<std::uint32_t> arguments = {})
        {
            std::array<std::uint32_t, 8> saved;
            for (std::size_t i = 0; i < saved.size(); i++)
            {
                saved[i] = frame.GetRegister(static_cast<bjit::guest::Register>(i));
            }
            for (const auto& [reg, value] : registers)
            {
                frame.GetRegister(reg) = value;
            }
            const bjit::guest::CallResult result = frame.Call(function, std::span(arguments.begin(), arguments.size()));
            if (result.Status != bjit::guest::CallStatus::Returned)
            {
                return std::nullopt;
            }
            for (std::size_t i = 0; i < saved.size(); i++)
            {
                frame.GetRegister(static_cast<bjit::guest::Register>(i)) = saved[i];
            }
            return result.EAX;
        }

        struct SurfaceShape
        {
            std::uint32_t Width;
            std::uint32_t Height;
            std::uint32_t Pitch;
        };

        SurfaceShape shapeOf(const layout::Surface& surface)
        {
            if (surface.Size == 0)
            {
                // A swizzled surface, such as a level of a swizzled texture: rows are as
                // wide as the surface.
                const std::uint32_t width = 1u << (surface.Format >> 20 & 0xF);
                const std::uint32_t height = 1u << (surface.Format >> 24 & 0xF);
                return { width, height, width * bytesPerPixel(static_cast<Format>(surface.Format >> 8 & 0xFF)) };
            }
            return {
                (surface.Size & 0xFFF) + 1,
                (surface.Size >> 12 & 0xFFF) + 1,
                ((surface.Size >> 24) + 1) * PitchAlignment,
            };
        }
    }

    Device::Device(bkrnl::Kernel& kernel, nv2a::GPUThread& gpu, bool paced) :
        m_Kernel(kernel),
        m_GPU(gpu),
        m_Push(kernel, gpu),
        m_Paced(paced),
        m_VerticalBlank(kernel)
    {
    }

    Device::~Device()
    {
        for (const bjit::guest::Address surface : m_Surfaces)
        {
            destroySurface(surface);
        }
        if (m_GPUTime)
        {
            m_Kernel.freePool(m_GPUTime);
        }
    }

    std::uint32_t Device::create(bjit::guest::Address presentParameters, std::uint32_t behaviorFlags, bjit::guest::Address returnedDevice)
    {
        if (returnedDevice)
        {
            bjit::guest::Store<std::uint32_t>(returnedDevice, 0);
        }
        if (m_Created || !presentParameters)
        {
            return InvalidCall;
        }
        const auto parameters = bjit::guest::Load<layout::PresentParameters>(presentParameters);
        const auto backFormat = static_cast<Format>(parameters.BackBufferFormat);
        const auto depthFormat = static_cast<Format>(parameters.AutoDepthStencilFormat);
        const std::uint32_t width = parameters.BackBufferWidth ? parameters.BackBufferWidth : 640;
        const std::uint32_t height = parameters.BackBufferHeight ? parameters.BackBufferHeight : 480;
        logLine("d3d: device {}x{}, format {:#x}, {} back buffers, multisample {:#x}, depth {:#x}, flags {:#x}, interval {:#x}", width, height, parameters.BackBufferFormat, parameters.BackBufferCount, parameters.MultiSampleType, parameters.EnableAutoDepthStencil ? parameters.AutoDepthStencilFormat : 0, parameters.Flags, parameters.FullScreenPresentationInterval);
        if (colorSurfaceFormat(backFormat) == nv2a::ColorFormat::None || (parameters.EnableAutoDepthStencil && zetaSurfaceFormat(depthFormat) == nv2a::ZetaFormat::None))
        {
            return InvalidCall;
        }

        std::memset(&state(), 0, sizeof(layout::Device));
        layout::Device& device = state();
        bjit::guest::Store<bjit::guest::Address>(layout::Device::InstancePointer, layout::Device::Instance);
        device.Flags = behaviorFlags & PureDevice;
        device.VertexShader = layout::Device::FVFShader;

        std::uint32_t pushBufferSize = bjit::guest::Load<std::uint32_t>(layout::Settings::PushBufferSize);
        if (!pushBufferSize)
        {
            pushBufferSize = layout::Settings::DefaultPushBufferSize;
            bjit::guest::Store(layout::Settings::PushBufferSize, pushBufferSize);
        }
        m_GPUTime = m_Kernel.allocatePool(GPUTimeBlock);
        if (!m_GPUTime || !m_Push.allocate(pushBufferSize))
        {
            return OutOfMemory;
        }
        std::memset(bjit::guest::ToPointer<void>(m_GPUTime), 0, GPUTimeBlock);
        bjit::guest::WriteMarks::Note(m_GPUTime, GPUTimeBlock);
        device.GPUTime = m_GPUTime;
        device.Push = m_Push.base();
        device.PushThreshold = m_Push.threshold();
        device.PushBase = m_Push.base();
        device.PushLimit = m_Push.limit();

        // A front buffer and the back buffers; the first back buffer is drawn into first.
        const bjit::guest::Address front = createSurface(width, height, backFormat);
        const bjit::guest::Address back = createSurface(width, height, backFormat);
        const bjit::guest::Address depth = parameters.EnableAutoDepthStencil ? createSurface(width, height, depthFormat) : 0;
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
            const nv2a::ZetaSurface zeta = zetaSurface(depth);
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

        const nv2a::ColorSurface backSurface = colorSurface(back);
        m_GPU.setBackBuffer(backSurface.Memory.Address, { backSurface.Memory.Width, backSurface.Memory.Height });
        m_GPU.setSurfaces(backSurface, zetaSurface(depth));
        initializeEvents();
        // D3DPRESENT_INTERVAL_DEFAULT is one vertical blank.
        // The swaps read it from the render state, which the title may change.
        bjit::guest::Store(layout::RenderState::PresentationInterval, parameters.FullScreenPresentationInterval);
        m_Created = true;
        m_VerticalBlank.startClock(VerticalBlank::ConsolePeriod);
        if (returnedDevice)
        {
            bjit::guest::Store<bjit::guest::Address>(returnedDevice, layout::Device::Instance);
        }
        return OK;
    }

    bjit::guest::Address Device::makeSpace(std::uint32_t bytes)
    {
        layout::Device& device = state();
        device.Push = m_Push.makeSpace(device.Push, bytes);
        device.PushThreshold = m_Push.threshold();
        device.PushBase = m_Push.base();
        device.PushLimit = m_Push.limit();
        completeWork();
        return device.Push;
    }

    void Device::kickOff()
    {
        m_Push.execute(state().Push);
        completeWork();
    }

    void Device::setInterface(bool drawing)
    {
        if (!m_Created)
        {
            return;
        }
        m_Push.execute(state().Push);
        m_GPU.setInterface(drawing);
    }

    void Device::repeatFrame()
    {
        if (!m_Created)
        {
            return;
        }
        m_Push.execute(state().Push);
        m_GPU.repeatFrame();
    }

    std::uint32_t Device::createNativeImage(render::Extent size)
    {
        if (!m_Created || size.Width == 0 || size.Height == 0)
        {
            return 0;
        }
        const std::uint32_t image = m_NextNativeImage++;
        m_GPU.createNativeImage(image, size);
        return image;
    }

    void Device::updateNativeImage(std::uint32_t image, std::span<const std::byte> texels, std::uint32_t rowPitch)
    {
        if (m_Created)
        {
            m_GPU.updateNativeImage(image, texels, rowPitch);
        }
    }

    void Device::destroyNativeImage(std::uint32_t image)
    {
        if (m_Created)
        {
            m_GPU.destroyNativeImage(image);
        }
    }

    void Device::drawNative(std::uint32_t image, std::span<const nv2a::NativeVertex> vertices, nv2a::NativeClip clip)
    {
        if (!m_Created)
        {
            return;
        }
        m_Push.execute(state().Push);
        m_GPU.drawNative(image, vertices, clip);
    }

    void Device::blockOnTime(std::uint32_t time)
    {
        kickOff();
        m_GPU.waitFor(time);
    }

    void Device::drawVertices(bjit::guest::CallFrame& frame, std::uint32_t primitive, std::uint32_t start, std::uint32_t count)
    {
        if (!callWithRegisters(frame, symbols::CDevice_SetStateVB, {}, { layout::Device::Instance, 0 }))
        {
            return;
        }
        m_Push.execute(state().Push);
        m_GPU.drawArrays(static_cast<nv2a::Primitive>(primitive), start, count);
    }

    void Device::drawIndexedVertices(bjit::guest::CallFrame& frame, std::uint32_t primitive, std::uint32_t count, bjit::guest::Address indices)
    {
        if (!callWithRegisters(frame, symbols::CDevice_SetStateVB, {}, { layout::Device::Instance, state().IndexBase }))
        {
            return;
        }
        m_Push.execute(state().Push);
        if (indices && count)
        {
            m_GPU.drawElements(static_cast<nv2a::Primitive>(primitive), std::span(bjit::guest::ToPointer<const std::uint16_t>(indices), count));
        }
        finishDraw(frame);
    }

    void Device::drawVerticesUP(bjit::guest::CallFrame& frame, std::uint32_t primitive, std::uint32_t count, bjit::guest::Address vertices, std::uint32_t stride)
    {
        if (!callWithRegisters(frame, symbols::CDevice_SetStateUP, { { bjit::guest::Register::ESI, layout::Device::Instance } }))
        {
            return;
        }
        layout::Device& device = state();
        m_Push.execute(device.Push);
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
                m_GPU.drawInline(static_cast<nv2a::Primitive>(primitive), std::span(source, bytes));
            }
            else
            {
                m_PackedVertices.resize(bytes / 4);
                auto* packed = reinterpret_cast<std::byte*>(m_PackedVertices.data());
                for (std::uint32_t vertex = 0; vertex < count; vertex++)
                {
                    for (std::uint32_t span = 0; span < spans; span++)
                    {
                        const std::uint32_t spanBytes = device.UPSpans[span].Words * 4;
                        std::memcpy(packed, source, spanBytes);
                        packed += spanBytes;
                        // Skips go back where the inputs are out of order.
                        source += std::ptrdiff_t{ spanBytes } + device.UPSpans[span].Skip;
                    }
                }
                m_GPU.drawInline(static_cast<nv2a::Primitive>(primitive), std::as_bytes(std::span(m_PackedVertices)));
            }
        }
        finishDraw(frame);
    }

    void Device::finishDraw(bjit::guest::CallFrame& frame)
    {
        layout::Device& device = state();
        const std::uint32_t flags = device.Flags;
        device.Flags = flags & ~(layout::Device::Drawing | layout::Device::FenceAfterDraw);
        if (flags & layout::Device::FenceAfterDraw)
        {
            static_cast<void>(callWithRegisters(frame, symbols::D3D_SetFence, {}, { 1 }));
        }
    }

    void Device::limitFrames()
    {
        using Clock = std::chrono::steady_clock;
        const std::uint32_t limit = m_FrameLimit.load(std::memory_order_relaxed);
        const Clock::time_point now = Clock::now();
        if (limit == 0)
        {
            m_NextSwap = now;
            return;
        }
        const std::chrono::nanoseconds period(1'000'000'000ull / limit);
        m_NextSwap += period;
        // After a stall, such as a load, from now rather than catching up.
        if (m_NextSwap < now - period)
        {
            m_NextSwap = now;
        }
        // Sleeps to the time. Where a sleep wakes late by about the same each time, as on
        // Linux by its timer slack, the frames keep their spacing, the schedule being
        // absolute; no core is spent waiting.
        std::this_thread::sleep_until(m_NextSwap);
    }

    void Device::waitToSwap()
    {
        while (m_Held.load())
        {
            m_Held.wait(true);
        }
        limitFrames();
        const std::uint32_t blanks = m_Created && m_Paced ? verticalBlanksOf(bjit::guest::Load<std::uint32_t>(layout::RenderState::PresentationInterval)) : 0;
        if (blanks)
        {
            m_VerticalBlank.waitPast(m_ShownAt + blanks - 1);
        }
    }

    std::uint32_t Device::swap(std::uint32_t flags)
    {
        layout::Device& device = state();
        if (!flags)
        {
            flags = SwapDefault;
        }
        kickOff();
        if (flags & SwapFinish)
        {
            // The vertical blank that shows the swap loads the ramp the title set for it
            // (0x273BC1 to 0x273BEF).
            const std::uint32_t parity = device.SwapCount & 1;
            if (device.GammaRampPending[parity])
            {
                const layout::GammaRamp& ramp = device.GammaRamps[parity];
                m_GPU.setGammaRamp(ramp.Red, ramp.Green, ramp.Blue);
                device.GammaRampPending[parity] = 0;
            }
            // One back buffer, drawn into again once shown: the renderer has copied it by then.
            m_GPU.present(colorSurface(device.BackBuffer));
            device.SwapCount++;
            device.FlipCount = device.SwapCount;
            m_ShownAt = m_VerticalBlank.count();
            // The state the frame's end pushed must be pushed again (0x277456).
            bjit::guest::Store(layout::Device::DirtyFlags, bjit::guest::Load<std::uint32_t>(layout::Device::DirtyFlags) | layout::Device::DirtyAfterSwap);
        }
        m_Swaps.fetch_add(1, std::memory_order_relaxed);
        return device.SwapCount;
    }

    void Device::completeWork()
    {
        m_GPU.reach(m_GPUTime, state().Time);
    }

    bjit::guest::Address Device::createSurface(std::uint32_t width, std::uint32_t height, Format format)
    {
        const std::uint32_t pitch = (width * bytesPerPixel(format) + PitchAlignment - 1) / PitchAlignment * PitchAlignment;
        const bjit::guest::Address data = m_Kernel.allocateContiguous(pitch * height);
        const bjit::guest::Address header = m_Kernel.allocatePool(sizeof(layout::Surface));
        if (!data || !header)
        {
            if (data)
            {
                m_Kernel.freeContiguous(data);
            }
            if (header)
            {
                m_Kernel.freePool(header);
            }
            return 0;
        }
        const layout::Surface surface{
            .Common = layout::Surface::CreatedByLibrary | layout::Surface::TypeSurface | 1,
            .Data = data - PhysicalWindow,
            .Lock = 0,
            .Format = SurfaceFormatBits | static_cast<std::uint32_t>(linearFormat(format)) << 8,
            .Size = (width - 1) | (height - 1) << 12 | (pitch / PitchAlignment - 1) << 24,
            .Parent = 0,
        };
        bjit::guest::Store(header, surface);
        m_Surfaces.push_back(header);
        return header;
    }

    void Device::destroySurface(bjit::guest::Address header)
    {
        const auto surface = bjit::guest::Load<layout::Surface>(header);
        m_Kernel.freeContiguous(surface.Data + PhysicalWindow);
        m_Kernel.freePool(header);
    }

    void Device::initializeEvents()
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

    void Device::setRenderTarget(bjit::guest::CallFrame& frame, bjit::guest::Address target, bjit::guest::Address depth)
    {
        using bjit::guest::Register;
        layout::Device& device = state();
        if (!target)
        {
            target = device.RenderTarget;
        }
        // What the title drew before goes to the surfaces it drew into.
        kickOff();

        // In the library's order (0x26A443 to 0x26A4EB): the new target's reference first, so
        // that setting the same target again does not destroy it.
        addInternalReference(target);
        releaseInternalReference(frame, device.RenderTarget);
        device.RenderTarget = target;
        releaseInternalReference(frame, device.DepthStencil);
        device.DepthStencil = depth;
        if (depth)
        {
            addInternalReference(depth);
            const bjit::guest::Address depthScale = layout::Device::Instance + offsetof(layout::Device, DepthScale);
            if (!callWithRegisters(frame, symbols::D3D_StoreDepthScale, { { Register::ECX, depth }, { Register::EAX, depthScale } }))
            {
                return;
            }
            const std::optional<std::uint32_t> pitch = callWithRegisters(frame, symbols::D3D_SurfacePitch, { { Register::ESI, depth } });
            if (!pitch)
            {
                return;
            }
            device.DepthPitch = *pitch;
        }
        pushSurfaceState(target, depth);
        const std::optional<std::uint32_t> format = callWithRegisters(frame, symbols::D3D_SurfaceFormat, { { Register::ECX, target }, { Register::ESI, depth } });
        if (!format)
        {
            return;
        }
        device.SurfaceFormat = *format;
        // The shape the viewport and scissors read, and the viewport reset to the whole target.
        if (!callWithRegisters(frame, symbols::D3D_UpdateTargetShape, { { Register::EAX, layout::Device::Instance } }, { layout::Viewport::WholeTarget }))
        {
            return;
        }
        if (!callWithRegisters(frame, symbols::D3DDevice_SetRenderState_Dxt1NoiseEnable, {}, { bjit::guest::Load<std::uint32_t>(layout::RenderState::Dxt1NoiseEnable) }))
        {
            return;
        }
        m_GPU.setSurfaces(colorSurface(target), zetaSurface(depth));
    }

    void Device::addInternalReference(bjit::guest::Address resource)
    {
        const std::uint32_t common = bjit::guest::Load<std::uint32_t>(resource);
        const auto parent = bjit::guest::Load<bjit::guest::Address>(resource + offsetof(layout::Surface, Parent));
        if ((common & layout::Surface::DeviceReferenceMask) == 0 && (common & layout::Surface::TypeMask) == layout::Surface::TypeSurface && parent)
        {
            bjit::guest::Store(parent, bjit::guest::Load<std::uint32_t>(parent) + layout::Surface::DeviceReference);
        }
        bjit::guest::Store(resource, common + layout::Surface::DeviceReference);
    }

    void Device::releaseInternalReference(bjit::guest::CallFrame& frame, bjit::guest::Address resource)
    {
        if (!resource)
        {
            return;
        }
        // A surface of a texture marks the texture (0x26A477 to 0x26A483).
        const auto parent = bjit::guest::Load<bjit::guest::Address>(resource + offsetof(layout::Surface, Parent));
        const bjit::guest::Address owner = parent ? parent : resource;
        bjit::guest::Store(owner + offsetof(layout::Surface, Lock), state().Time);
        callWithRegisters(frame, symbols::D3D_InternalRelease, { { bjit::guest::Register::ESI, resource } });
    }

    void Device::pushSurfaceState(bjit::guest::Address target, bjit::guest::Address depth)
    {
        using namespace nv2a::kelvin;
        layout::Device& device = state();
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
        if (depth && isFloatDepth(static_cast<Format>(bjit::guest::Load<layout::Surface>(depth).Format >> 8 & 0xFF)))
        {
            control0 |= Control0FloatDepth;
        }
        const bool stencil = bjit::guest::Load<std::uint32_t>(layout::RenderState::StencilEnable) != 0;
        push({ methodHeader(SetControl0), control0, methodHeader(SetDepthTestEnable), zEnable != 0 && depth, methodHeader(SetStencilTestEnable), stencil && depth });
        // 0x26A6C5 to 0x26A6EA.
        if ((device.Flags & layout::Device::FlipStallPending) && target == device.BackBuffer)
        {
            device.Flags &= ~layout::Device::FlipStallPending;
            push({ methodHeader(FlipStall), 0 });
        }
    }

    void Device::push(std::initializer_list<std::uint32_t> words)
    {
        layout::Device& device = state();
        const auto bytes = static_cast<std::uint32_t>(words.size() * 4);
        if (device.Push >= device.PushThreshold)
        {
            makeSpace(bytes);
        }
        for (const std::uint32_t word : words)
        {
            bjit::guest::Store(device.Push, word);
            device.Push += 4;
        }
    }

    nv2a::ColorSurface Device::colorSurface(bjit::guest::Address header) const
    {
        if (!header)
        {
            return {};
        }
        const auto surface = bjit::guest::Load<layout::Surface>(header);
        const SurfaceShape shape = shapeOf(surface);
        return {
            .Memory = { surface.Data + PhysicalWindow, shape.Pitch, shape.Width, shape.Height },
            .Format = colorSurfaceFormat(static_cast<Format>(surface.Format >> 8 & 0xFF)),
        };
    }

    nv2a::ZetaSurface Device::zetaSurface(bjit::guest::Address header) const
    {
        if (!header)
        {
            return {};
        }
        const auto surface = bjit::guest::Load<layout::Surface>(header);
        const SurfaceShape shape = shapeOf(surface);
        return {
            .Memory = { surface.Data + PhysicalWindow, shape.Pitch, shape.Width, shape.Height },
            .Format = zetaSurfaceFormat(static_cast<Format>(surface.Format >> 8 & 0xFF)),
        };
    }
}
