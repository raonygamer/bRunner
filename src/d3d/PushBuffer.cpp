#include <brunner/d3d/PushBuffer.hpp>

#include "Log.hpp"

#include <algorithm>
#include <span>

namespace brunner::d3d
{
    PushBuffer::PushBuffer(bkrnl::Kernel& kernel, nv2a::GPUThread& gpu) :
        m_Kernel(kernel),
        m_GPU(gpu)
    {
    }

    PushBuffer::~PushBuffer()
    {
        if (m_Base)
        {
            m_Kernel.freeContiguous(m_Base);
        }
    }

    bool PushBuffer::allocate(std::uint32_t size)
    {
        const std::uint32_t rounded = (std::max(size, 2 * Slack) + 0xFFF) & ~0xFFFu;
        const bjit::Address base = m_Kernel.allocateContiguous(rounded);
        if (!base)
        {
            return false;
        }
        if (m_Base)
        {
            m_Kernel.freeContiguous(m_Base);
        }
        m_Base = base;
        m_Size = rounded;
        m_Read = base;
        return true;
    }

    void PushBuffer::execute(bjit::Address push)
    {
        if (push < m_Read || push > limit())
        {
            logLine("d3d: the push pointer {:#010x} left the push buffer {:#010x} to {:#010x}", push, m_Base, limit());
            m_Read = push;
            return;
        }
        m_GPU.execute(std::span(bjit::toPointer<const std::uint32_t>(m_Read), (push - m_Read) / 4));
        m_Read = push;
    }

    bjit::Address PushBuffer::makeSpace(bjit::Address push, std::uint32_t bytes)
    {
        execute(push);
        m_GPU.restart();
        if (bytes > m_Size - Slack && !allocate(bytes + Slack))
        {
            logLine("d3d: no memory for a {}-byte push buffer", bytes + Slack);
        }
        m_Read = m_Base;
        return m_Base;
    }
}
