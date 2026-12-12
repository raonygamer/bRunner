#include <runner/d3d/Direct3D.hpp>

#include <runner/d3d/Symbols.hpp>
#include <runner/game/Bindings.hpp>

#include <algorithm>

namespace runner::d3d
{
    using bjit::guest::CallFrame;
    using bjit::guest::CallingConvention;
    using bjit::guest::Register;

    template <typename Function>
    void Direct3D::bind(bjit::guest::Address address, CallingConvention convention, std::uint32_t argumentCount, Function function)
    {
        m_Recompiler.BindFunction(address, [this, function = std::move(function)](CallFrame& frame)
        {
            std::scoped_lock lock(m_Mutex);
            function(frame);
        }, convention, argumentCount, game::LibraryTraits);
        m_Bound.push_back(address);
    }

    Direct3D::Direct3D(bjit::guest::Machine& recompiler, bkrnl::Kernel& kernel, nv2a::GPUThread& gpu, bool paced) :
        m_Recompiler(recompiler),
        m_Device(kernel, gpu, paced)
    {
        bind(symbols::Direct3D_CreateDevice, CallingConvention::Stdcall, 6, [this](CallFrame& frame)
        {
            frame.SetResult(m_Device.create(frame.GetArgument(4), frame.GetArgument(3), frame.GetArgument(5)));
        });
        bind(symbols::D3DDevice_MakeSpace, CallingConvention::Cdecl, 0, [this](CallFrame& frame)
        {
            frame.SetResult(m_Device.makeSpace(0));
        });
        bind(symbols::D3D_MakeRequestedSpace, CallingConvention::Stdcall, 1, [this](CallFrame& frame)
        {
            const std::uint32_t needed = frame.GetRegister(Register::EAX);
            frame.SetResult(m_Device.makeSpace(std::max(needed, frame.GetArgument(0))));
        });
        bind(symbols::CDevice_KickOff, CallingConvention::Cdecl, 0, [this](CallFrame&)
        {
            m_Device.kickOff();
        });
        bind(symbols::D3D_BlockOnTime, CallingConvention::Stdcall, 2, [this](CallFrame& frame)
        {
            m_Device.blockOnTime(frame.GetArgument(0));
        });
        bind(symbols::D3DDevice_SetRenderTarget, CallingConvention::Stdcall, 2, [this](CallFrame& frame)
        {
            m_Device.setRenderTarget(frame, frame.GetArgument(0), frame.GetArgument(1));
        });
        bind(symbols::D3DDevice_DrawVertices, CallingConvention::Stdcall, 3, [this](CallFrame& frame)
        {
            m_Device.drawVertices(frame, frame.GetArgument(0), frame.GetArgument(1), frame.GetArgument(2));
        });
        bind(symbols::D3DDevice_DrawIndexedVertices, CallingConvention::Stdcall, 3, [this](CallFrame& frame)
        {
            m_Device.drawIndexedVertices(frame, frame.GetArgument(0), frame.GetArgument(1), frame.GetArgument(2));
        });
        bind(symbols::D3DDevice_DrawVerticesUP, CallingConvention::Stdcall, 4, [this](CallFrame& frame)
        {
            m_Device.drawVerticesUP(frame, frame.GetArgument(0), frame.GetArgument(1), frame.GetArgument(2), frame.GetArgument(3));
        });
        // The wait for the display is outside the lock, so that other threads' calls go on.
        m_Recompiler.BindFunction(symbols::D3DDevice_Swap, [this](CallFrame& frame)
        {
            m_Device.waitToSwap();
            std::scoped_lock lock(m_Mutex);
            frame.SetResult(m_Device.swap(frame.GetArgument(0)));
        }, CallingConvention::Stdcall, 1, game::LibraryTraits);
        m_Bound.push_back(symbols::D3DDevice_Swap);
    }

    Direct3D::~Direct3D()
    {
        m_Recompiler.RequestStop();
        static_cast<void>(m_Recompiler.WaitForStop());
        for (const bjit::guest::Address address : m_Bound)
        {
            static_cast<void>(m_Recompiler.UnbindFunction(address));
        }
    }
}
