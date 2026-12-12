#include "LogControl.hpp"

#include "Log.hpp"

#include <bjit/guest/Machine.hpp>
#include <bkrnl/Kernel.hpp>

#include <algorithm>

namespace runner
{
    namespace
    {
        std::atomic<LogControl*> s_Current = nullptr;

        static_assert(static_cast<std::uint32_t>(KernelLog::Debug) == static_cast<std::uint32_t>(bkrnl::LogCategory::Debug));
        static_assert(static_cast<std::uint32_t>(KernelLog::Diagnostics) == static_cast<std::uint32_t>(bkrnl::LogCategory::Diagnostics));
        static_assert(static_cast<std::uint32_t>(KernelLog::Threads) == static_cast<std::uint32_t>(bkrnl::LogCategory::Threads));
        static_assert(static_cast<std::uint32_t>(KernelLog::Memory) == static_cast<std::uint32_t>(bkrnl::LogCategory::Memory));
        static_assert(static_cast<std::uint32_t>(KernelLog::Files) == static_cast<std::uint32_t>(bkrnl::LogCategory::Files));
        static_assert(static_cast<std::uint32_t>(KernelLog::Sections) == static_cast<std::uint32_t>(bkrnl::LogCategory::Sections));
        static_assert(AllKernelLogs == bkrnl::AllLogCategories);
    }

    void publishLine(LogSource source, std::uint32_t category, std::string_view line)
    {
        if (LogControl* const control = s_Current.load(std::memory_order_acquire))
        {
            control->publish(source, category, line);
        }
    }

    LogControl::LogControl(const Diagnostics& diagnostics) :
        m_Diagnostics(diagnostics),
        m_Start(std::chrono::steady_clock::now())
    {
        s_Current.store(this, std::memory_order_release);
    }

    LogControl::~LogControl()
    {
        s_Current.store(nullptr, std::memory_order_release);
    }

    void LogControl::attach(bjit::guest::Machine* recompiler)
    {
        std::scoped_lock lock(m_RequestMutex);
        m_Recompiler = recompiler;
        if (m_Recompiler)
        {
            m_Recompiler->SetLog(jitSink(), jitCategories());
        }
    }

    void LogControl::attach(bkrnl::Kernel* kernel)
    {
        std::scoped_lock lock(m_RequestMutex);
        m_Kernel = kernel;
        if (m_Kernel)
        {
            m_Kernel->setLogCategories(kernelCategories());
        }
    }

    bjit::LogSink LogControl::jitSink()
    {
        return [this](bjit::LogCategory category, std::string_view line)
        {
            const auto bit = static_cast<std::uint32_t>(category);
            if ((m_Diagnostics.jitCategories() & bit) != 0)
            {
                writeLine(m_Diagnostics.decorate(category, line));
            }
            if ((m_FedJIT.load(std::memory_order_relaxed) & bit) != 0)
            {
                publish(LogSource::JIT, bit, line);
            }
        };
    }

    bkrnl::LogSink LogControl::kernelSink()
    {
        // The title's debug output and the kernel's diagnostics come in always.
        return [this](bkrnl::LogCategory category, std::string_view line)
        {
            constexpr auto Always = static_cast<std::uint32_t>(bkrnl::LogCategory::Debug | bkrnl::LogCategory::Diagnostics);
            const auto bit = static_cast<std::uint32_t>(category);
            if ((m_Diagnostics.kernelCategories() & bit) != 0)
            {
                writeLine(m_Diagnostics.decorate(category, line));
            }
            if (((m_FedKernel.load(std::memory_order_relaxed) | Always) & bit) != 0)
            {
                publish(LogSource::Kernel, bit, line);
            }
        };
    }

    bjit::LogCategories LogControl::jitCategories() const noexcept
    {
        return m_Diagnostics.jitCategories() | m_FedJIT.load(std::memory_order_relaxed);
    }

    bkrnl::LogCategories LogControl::kernelCategories() const noexcept
    {
        return m_Diagnostics.kernelCategories() | m_FedKernel.load(std::memory_order_relaxed);
    }

    void LogControl::publish(LogSource source, std::uint32_t category, std::string_view text)
    {
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - m_Start).count();
        std::scoped_lock lock(m_LinesMutex);
        LogLine& slot = m_Lines[m_Last % Capacity];
        slot.Sequence = ++m_Last;
        slot.Source = source;
        slot.Category = category;
        slot.Seconds = seconds;
        slot.Text.assign(text);
    }

    std::uint64_t LogControl::read(std::uint64_t after, std::vector<LogLine>& lines) const
    {
        std::scoped_lock lock(m_LinesMutex);
        const std::uint64_t oldest = m_Last > Capacity ? m_Last - Capacity + 1 : 1;
        const std::uint64_t first = std::max(after + 1, oldest);
        lines.resize(first <= m_Last ? m_Last - first + 1 : 0);
        for (LogLine& line : lines)
        {
            const LogLine& held = m_Lines[(first + static_cast<std::uint64_t>(&line - lines.data()) - 1) % Capacity];
            line.Sequence = held.Sequence;
            line.Source = held.Source;
            line.Category = held.Category;
            line.Seconds = held.Seconds;
            line.Text.assign(held.Text);
        }
        return std::max(after, m_Last);
    }

    std::uint64_t LogControl::last() const
    {
        std::scoped_lock lock(m_LinesMutex);
        return m_Last;
    }

    std::uint32_t LogControl::request(std::uint32_t jit, std::uint32_t kernel)
    {
        std::scoped_lock lock(m_RequestMutex);
        const std::uint32_t id = m_NextRequest++;
        m_Requests[id] = { .JIT = jit & builtJITCategories(), .Kernel = kernel & builtKernelCategories() };
        apply();
        return id;
    }

    void LogControl::release(std::uint32_t request)
    {
        std::scoped_lock lock(m_RequestMutex);
        if (m_Requests.erase(request) != 0)
        {
            apply();
        }
    }

    std::uint32_t LogControl::builtJITCategories() const noexcept
    {
        return bjit::logBuilt() ? bjit::AllLogCategories : 0;
    }

    std::uint32_t LogControl::builtKernelCategories() const noexcept
    {
        return bkrnl::builtLogCategories();
    }

    void LogControl::apply()
    {
        std::uint32_t jit = 0;
        std::uint32_t kernel = 0;
        for (const auto& [id, wanted] : m_Requests)
        {
            jit |= wanted.JIT;
            kernel |= wanted.Kernel;
        }
        const bool jitChanged = m_FedJIT.exchange(jit, std::memory_order_relaxed) != jit;
        m_FedKernel.store(kernel, std::memory_order_relaxed);
        // bJIT drops its sink's work for the categories off: only where they change.
        if (m_Recompiler && jitChanged)
        {
            m_Recompiler->SetLog(jitSink(), jitCategories());
        }
        if (m_Kernel)
        {
            m_Kernel->setLogCategories(kernelCategories());
        }
    }
}
