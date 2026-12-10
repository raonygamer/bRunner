#include <runner/d3d/Direct3D.hpp>

#include <runner/d3d/Symbols.hpp>

#include <algorithm>

namespace runner::d3d
{
    using bjit::CallFrame;
    using bjit::CallingConvention;
    using bjit::Register;

    template <typename Function>
    void Direct3D::bind(bjit::Address address, CallingConvention convention, std::uint32_t argumentCount, Function function)
    {
        m_Recompiler.bindFunction(address, [this, function = std::move(function)](CallFrame& frame)
        {
            std::scoped_lock lock(m_Mutex);
            function(frame);
        }, convention, argumentCount, m_Traits);
        m_Bound.push_back(address);
    }

    Direct3D::Direct3D(bjit::Recompiler& recompiler, bkrnl::Kernel& kernel, nv2a::GPUThread& gpu, bool paced) :
        m_Recompiler(recompiler),
        m_Traits{ .X87 = gpu.threaded() ? bjit::X87Use::Leaves : bjit::X87Use::Arbitrary },
        m_Device(kernel, gpu, paced)
    {
        bind(symbols::Direct3D_CreateDevice, CallingConvention::Stdcall, 6, [this](CallFrame& frame)
        {
            frame.returns(m_Device.create(frame.argument(4), frame.argument(3), frame.argument(5)));
        });
        bind(symbols::D3DDevice_MakeSpace, CallingConvention::Cdecl, 0, [this](CallFrame& frame)
        {
            frame.returns(m_Device.makeSpace(0));
        });
        bind(symbols::D3D_MakeRequestedSpace, CallingConvention::Stdcall, 1, [this](CallFrame& frame)
        {
            const std::uint32_t needed = frame.registerValue(Register::EAX);
            frame.returns(m_Device.makeSpace(std::max(needed, frame.argument(0))));
        });
        bind(symbols::CDevice_KickOff, CallingConvention::Cdecl, 0, [this](CallFrame&)
        {
            m_Device.kickOff();
        });
        bind(symbols::D3D_BlockOnTime, CallingConvention::Stdcall, 2, [this](CallFrame& frame)
        {
            m_Device.blockOnTime(frame.argument(0));
        });
        bind(symbols::D3DDevice_SetRenderTarget, CallingConvention::Stdcall, 2, [this](CallFrame& frame)
        {
            m_Device.setRenderTarget(frame, frame.argument(0), frame.argument(1));
        });
        bind(symbols::D3DDevice_DrawVertices, CallingConvention::Stdcall, 3, [this](CallFrame& frame)
        {
            m_Device.drawVertices(frame, frame.argument(0), frame.argument(1), frame.argument(2));
        });
        bind(symbols::D3DDevice_DrawIndexedVertices, CallingConvention::Stdcall, 3, [this](CallFrame& frame)
        {
            m_Device.drawIndexedVertices(frame, frame.argument(0), frame.argument(1), frame.argument(2));
        });
        bind(symbols::D3DDevice_DrawVerticesUP, CallingConvention::Stdcall, 4, [this](CallFrame& frame)
        {
            m_Device.drawVerticesUP(frame, frame.argument(0), frame.argument(1), frame.argument(2), frame.argument(3));
        });
        // The wait for the display is outside the lock, so that other threads' calls go on.
        m_Recompiler.bindFunction(symbols::D3DDevice_Swap, [this](CallFrame& frame)
        {
            m_Device.waitToSwap();
            std::scoped_lock lock(m_Mutex);
            frame.returns(m_Device.swap(frame.argument(0)));
        }, CallingConvention::Stdcall, 1, m_Traits);
        m_Bound.push_back(symbols::D3DDevice_Swap);
    }

    Direct3D::~Direct3D()
    {
        m_Recompiler.requestStop();
        static_cast<void>(m_Recompiler.waitForStop());
        for (const bjit::Address address : m_Bound)
        {
            static_cast<void>(m_Recompiler.unbindFunction(address));
        }
    }
}
