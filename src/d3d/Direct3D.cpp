#include <runner/d3d/Direct3D.hpp>

#include <runner/d3d/Symbols.hpp>
#include <runner/game/Bindings.hpp>

#include "Log.hpp"

#include <algorithm>

namespace runner::d3d
{
    using bjit::guest::CallFrame;
    using bjit::guest::CallingConvention;
    using bjit::guest::Register;

    // One call into the replacement, outermost or nested. Debug builds report a second thread
    // coming in while another is inside.
    class Direct3D::Entry
    {
    public:
        explicit Entry([[maybe_unused]] Direct3D& direct3D) :
            m_Direct3D(direct3D)
        {
#ifndef NDEBUG
            const std::thread::id self = std::this_thread::get_id();
            const std::thread::id inside = direct3D.m_Caller.exchange(self, std::memory_order_acquire);
            if (inside != std::thread::id{} && inside != self)
            {
                logLine("d3d: two threads inside Direct3D at once");
            }
            direct3D.m_Depth++;
#endif
        }

        ~Entry()
        {
#ifndef NDEBUG
            if (--m_Direct3D.m_Depth == 0)
            {
                m_Direct3D.m_Caller.store(std::thread::id{}, std::memory_order_release);
            }
#endif
        }

        Entry(const Entry&) = delete;
        Entry& operator=(const Entry&) = delete;

    private:
        [[maybe_unused]] Direct3D& m_Direct3D;
    };

    template <typename Function>
    void Direct3D::bind(bjit::guest::Address address, CallingConvention convention, std::uint32_t argumentCount, Function function)
    {
        m_Recompiler.BindFunction(address, [this, function = std::move(function)](CallFrame& frame)
        {
            const Entry entry(*this);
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
        m_Recompiler.BindFunction(symbols::D3DDevice_Swap, [this](CallFrame& frame)
        {
            const Entry entry(*this);
            m_Device.waitToSwap();
            frame.SetResult(m_Device.swap(frame.GetArgument(0)));
        }, CallingConvention::Stdcall, 1, game::LibraryTraits);
        m_Bound.push_back(symbols::D3DDevice_Swap);
    }

    void Direct3D::setInterface(bool drawing)
    {
        const Entry entry(*this);
        m_Device.setInterface(drawing);
    }

    void Direct3D::repeatFrame()
    {
        const Entry entry(*this);
        m_Device.repeatFrame();
    }

    std::uint32_t Direct3D::createNativeImage(render::Extent size)
    {
        const Entry entry(*this);
        return m_Device.createNativeImage(size);
    }

    void Direct3D::updateNativeImage(std::uint32_t image, std::span<const std::byte> texels, std::uint32_t rowPitch)
    {
        const Entry entry(*this);
        m_Device.updateNativeImage(image, texels, rowPitch);
    }

    void Direct3D::destroyNativeImage(std::uint32_t image)
    {
        const Entry entry(*this);
        m_Device.destroyNativeImage(image);
    }

    void Direct3D::drawNative(std::uint32_t image, std::span<const nv2a::NativeVertex> vertices, nv2a::NativeClip clip)
    {
        const Entry entry(*this);
        m_Device.drawNative(image, vertices, clip);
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
