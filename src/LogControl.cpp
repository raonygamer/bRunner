#include <runner/LogControl.hpp>

#include <runner/Log.hpp>

#include <bjit/guest/Machine.hpp>
#include <bkrnl/Kernel.hpp>

#include <algorithm>

namespace runner
{
    namespace
    {
        std::atomic<LogControl*> Current = nullptr; ///< Feed receiving process-wide messages while a title is running.

        static_assert(static_cast<std::uint32_t>(KernelLog::Debug) == static_cast<std::uint32_t>(bkrnl::LogCategory::Debug));
        static_assert(static_cast<std::uint32_t>(KernelLog::Diagnostics) == static_cast<std::uint32_t>(bkrnl::LogCategory::Diagnostics));
        static_assert(static_cast<std::uint32_t>(KernelLog::Threads) == static_cast<std::uint32_t>(bkrnl::LogCategory::Threads));
        static_assert(static_cast<std::uint32_t>(KernelLog::Memory) == static_cast<std::uint32_t>(bkrnl::LogCategory::Memory));
        static_assert(static_cast<std::uint32_t>(KernelLog::Files) == static_cast<std::uint32_t>(bkrnl::LogCategory::Files));
        static_assert(static_cast<std::uint32_t>(KernelLog::Sections) == static_cast<std::uint32_t>(bkrnl::LogCategory::Sections));
        static_assert(AllKernelLogs == bkrnl::AllLogCategories);
    }

    void PublishLine(LogSource source, std::uint32_t category, std::string_view line)
    {
        if (LogControl* const control = Current.load(std::memory_order_acquire))
        {
            control->Publish(source, category, line);
        }
    }

    LogControl::LogControl(const Diagnostics& logOptions) :
        diagnostics(logOptions),
        start(std::chrono::steady_clock::now())
    {
        Current.store(this, std::memory_order_release);
    }

    LogControl::~LogControl()
    {
        Current.store(nullptr, std::memory_order_release);
    }

    void LogControl::Attach(bjit::guest::Machine* guestMachine)
    {
        std::scoped_lock lock(requestMutex);
        machine = guestMachine;
        if (machine)
        {
            machine->SetLog(JITSink(), GetJITCategories());
        }
    }

    void LogControl::Attach(bkrnl::Kernel* guestKernel)
    {
        std::scoped_lock lock(requestMutex);
        kernel = guestKernel;
        if (kernel)
        {
            kernel->SetLogCategories(GetKernelCategories());
        }
    }

    bjit::LogSink LogControl::JITSink()
    {
        return [this](bjit::LogCategory category, std::string_view line)
        {
            const auto bit = static_cast<std::uint32_t>(category);
            if ((diagnostics.GetJITCategories() & bit) != 0)
            {
                WriteLine(diagnostics.Decorate(category, line));
            }
            if ((fedJIT.load(std::memory_order_relaxed) & bit) != 0)
            {
                Publish(LogSource::JIT, bit, line);
            }
        };
    }

    bkrnl::LogSink LogControl::KernelSink()
    {
        // The title's debug output and the kernel's diagnostics come in always.
        return [this](bkrnl::LogCategory category, std::string_view line)
        {
            constexpr auto Always = static_cast<std::uint32_t>(bkrnl::LogCategory::Debug | bkrnl::LogCategory::Diagnostics);
            const auto bit = static_cast<std::uint32_t>(category);
            if ((diagnostics.GetKernelCategories() & bit) != 0)
            {
                WriteLine(diagnostics.Decorate(category, line));
            }
            if (((fedKernel.load(std::memory_order_relaxed) | Always) & bit) != 0)
            {
                Publish(LogSource::Kernel, bit, line);
            }
        };
    }

    bjit::LogCategories LogControl::GetJITCategories() const noexcept
    {
        return diagnostics.GetJITCategories() | fedJIT.load(std::memory_order_relaxed);
    }

    bkrnl::LogCategories LogControl::GetKernelCategories() const noexcept
    {
        return diagnostics.GetKernelCategories() | fedKernel.load(std::memory_order_relaxed);
    }

    void LogControl::Publish(LogSource source, std::uint32_t category, std::string_view text)
    {
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        std::scoped_lock lock(linesMutex);
        LogEntry& slot = lines[last % Capacity];
        slot.Sequence = ++last;
        slot.Source = source;
        slot.Category = category;
        slot.Seconds = seconds;
        slot.Text.assign(text);
    }

    std::uint64_t LogControl::Read(std::uint64_t after, std::vector<LogEntry>& out) const
    {
        std::scoped_lock lock(linesMutex);
        const std::uint64_t oldest = last > Capacity ? last - Capacity + 1 : 1;
        const std::uint64_t first = std::max(after + 1, oldest);
        out.resize(first <= last ? last - first + 1 : 0);
        for (LogEntry& line : out)
        {
            const LogEntry& held = lines[(first + static_cast<std::uint64_t>(&line - out.data()) - 1) % Capacity];
            line.Sequence = held.Sequence;
            line.Source = held.Source;
            line.Category = held.Category;
            line.Seconds = held.Seconds;
            line.Text.assign(held.Text);
        }
        return std::max(after, last);
    }

    std::uint64_t LogControl::GetLast() const
    {
        std::scoped_lock lock(linesMutex);
        return last;
    }

    std::uint32_t LogControl::Request(std::uint32_t jit, std::uint32_t kernelCategories)
    {
        std::scoped_lock lock(requestMutex);
        const std::uint32_t id = nextRequest++;
        requests[id] = { .JIT = jit & GetBuiltJITCategories(), .Kernel = kernelCategories & GetBuiltKernelCategories() };
        Apply();
        return id;
    }

    void LogControl::Release(std::uint32_t request)
    {
        std::scoped_lock lock(requestMutex);
        if (requests.erase(request) != 0)
        {
            Apply();
        }
    }

    std::uint32_t LogControl::GetBuiltJITCategories() const noexcept
    {
        return bjit::LogBuilt() ? bjit::AllLogCategories : 0;
    }

    std::uint32_t LogControl::GetBuiltKernelCategories() const noexcept
    {
        return bkrnl::GetBuiltLogCategories();
    }

    void LogControl::Apply()
    {
        std::uint32_t jit = 0;
        std::uint32_t kernelBits = 0;
        for (const auto& [id, wanted] : requests)
        {
            jit |= wanted.JIT;
            kernelBits |= wanted.Kernel;
        }
        const bool jitChanged = fedJIT.exchange(jit, std::memory_order_relaxed) != jit;
        fedKernel.store(kernelBits, std::memory_order_relaxed);
        // bJIT drops its sink's work for the categories off: only where they change.
        if (machine && jitChanged)
        {
            machine->SetLog(JITSink(), GetJITCategories());
        }
        if (kernel)
        {
            kernel->SetLogCategories(GetKernelCategories());
        }
    }
}
