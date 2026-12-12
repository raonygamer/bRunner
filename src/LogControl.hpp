#pragma once

#include "Diagnostics.hpp"

#include <runner/LogFeed.hpp>

#include <bjit/Log.hpp>
#include <bkrnl/Log.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <map>
#include <mutex>

namespace bjit::guest
{
    class Machine;
}

namespace bkrnl
{
    class Kernel;
}

namespace runner
{
    // bRunner's log feed, and the categories bJIT and bKRNL log: those --log shows on
    // standard error (Diagnostics), with those the feed's readers ask for. Its lines are kept
    // in a ring of Capacity, each slot's text reused, so that what it holds stays bounded and
    // a burst of lines allocates nothing once the ring has filled. One while bRunner runs,
    // which bRunner's own lines reach through publishLine.
    class LogControl final : public LogFeed
    {
    public:
        static constexpr std::size_t Capacity = 1024;

        explicit LogControl(const Diagnostics& diagnostics);
        ~LogControl();
        LogControl(const LogControl&) = delete;
        LogControl& operator=(const LogControl&) = delete;

        // Logs bJIT's categories through recompiler, and bKRNL's through kernel once it is
        // there; null once either goes.
        void attach(bjit::guest::Machine* recompiler);
        void attach(bkrnl::Kernel* kernel);

        bjit::LogSink jitSink();
        bkrnl::LogSink kernelSink();
        bjit::LogCategories jitCategories() const noexcept;
        bkrnl::LogCategories kernelCategories() const noexcept;

        void publish(LogSource source, std::uint32_t category, std::string_view text);

        std::uint64_t read(std::uint64_t after, std::vector<LogLine>& lines) const override;
        std::uint64_t last() const override;
        std::uint32_t request(std::uint32_t jit, std::uint32_t kernel) override;
        void release(std::uint32_t request) override;
        std::uint32_t builtJITCategories() const noexcept override;
        std::uint32_t builtKernelCategories() const noexcept override;

    private:
        struct Wanted
        {
            std::uint32_t JIT = 0;
            std::uint32_t Kernel = 0;
        };

        // Sets the libraries' categories to --log's and the requests'.
        void apply();

        const Diagnostics& m_Diagnostics;
        const std::chrono::steady_clock::time_point m_Start;
        // The categories the readers asked for, which the sinks hand to the feed.
        std::atomic<std::uint32_t> m_FedJIT = 0;
        std::atomic<std::uint32_t> m_FedKernel = 0;

        mutable std::mutex m_LinesMutex;
        std::array<LogLine, Capacity> m_Lines;
        std::uint64_t m_Last = 0;

        std::mutex m_RequestMutex;
        std::map<std::uint32_t, Wanted> m_Requests;
        std::uint32_t m_NextRequest = 1;
        bjit::guest::Machine* m_Recompiler = nullptr;
        bkrnl::Kernel* m_Kernel = nullptr;
    };
}
