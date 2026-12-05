#pragma once

#include <brunner/Export.hpp>

#include <brunner/nv2a/GPUThread.hpp>

#include <bjit/Memory.hpp>
#include <bkrnl/Kernel.hpp>

#include <cstdint>

namespace brunner::d3d
{
    // The title memory the Direct3D library's inlined calls write methods into. Nothing
    // reads it as a ring: whatever the title writes goes to the NV2A layer when the library
    // makes space, kicks off or waits, and the write pointer then starts over.
    class BRUNNER_API PushBuffer
    {
    public:
        // Room the inlined calls may write past the threshold before they check it again.
        static constexpr std::uint32_t Slack = 0x1000;

        PushBuffer(bkrnl::Kernel& kernel, nv2a::GPUThread& gpu);
        ~PushBuffer();
        PushBuffer(const PushBuffer&) = delete;
        PushBuffer& operator=(const PushBuffer&) = delete;

        bool allocate(std::uint32_t size);

        bjit::Address base() const noexcept
        {
            return m_Base;
        }

        bjit::Address limit() const noexcept
        {
            return m_Base + m_Size;
        }

        bjit::Address threshold() const noexcept
        {
            return limit() - Slack;
        }

        // Hands the NV2A layer the methods written up to push.
        void execute(bjit::Address push);
        // Hands them over, then returns where to write next with at least bytes of room.
        bjit::Address makeSpace(bjit::Address push, std::uint32_t bytes);

    private:
        bkrnl::Kernel& m_Kernel;
        nv2a::GPUThread& m_GPU;
        bjit::Address m_Base = 0;
        std::uint32_t m_Size = 0;
        // The first word not handed over yet.
        bjit::Address m_Read = 0;
    };
}
