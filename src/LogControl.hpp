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
    // which bRunner's own lines reach through PublishLine.
    class LogControl final : public LogFeed
    {
    public:
        static constexpr std::size_t Capacity = 1024;

        explicit LogControl(const Diagnostics& logOptions);
        ~LogControl();
        LogControl(const LogControl&) = delete;
        LogControl& operator=(const LogControl&) = delete;

        // Logs bJIT's categories through machine, and bKRNL's through guestKernel once it is
        // there; null once either goes.
        void Attach(bjit::guest::Machine* guestMachine);
        void Attach(bkrnl::Kernel* guestKernel);

        bjit::LogSink JITSink();
        bkrnl::LogSink KernelSink();
        bjit::LogCategories GetJITCategories() const noexcept;
        bkrnl::LogCategories GetKernelCategories() const noexcept;

        void Publish(LogSource source, std::uint32_t category, std::string_view text);

        std::uint64_t Read(std::uint64_t after, std::vector<LogEntry>& lines) const override;
        std::uint64_t GetLast() const override;
        std::uint32_t Request(std::uint32_t jit, std::uint32_t kernel) override;
        void Release(std::uint32_t request) override;
        std::uint32_t GetBuiltJITCategories() const noexcept override;
        std::uint32_t GetBuiltKernelCategories() const noexcept override;

    private:
        struct Wanted
        {
            std::uint32_t JIT = 0;
            std::uint32_t Kernel = 0;
        };

        // Sets the libraries' categories to --log's and the requests'.
        void Apply();

        const Diagnostics& diagnostics;
        const std::chrono::steady_clock::time_point start;
        // The categories the readers asked for, which the sinks hand to the feed.
        std::atomic<std::uint32_t> fedJIT = 0;
        std::atomic<std::uint32_t> fedKernel = 0;

        mutable std::mutex linesMutex;
        std::array<LogEntry, Capacity> lines;
        std::uint64_t last = 0;

        std::mutex requestMutex;
        std::map<std::uint32_t, Wanted> requests;
        std::uint32_t nextRequest = 1;
        bjit::guest::Machine* machine = nullptr;
        bkrnl::Kernel* kernel = nullptr;
    };
}
