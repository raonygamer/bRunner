#pragma once

#include <runner/Export.hpp>

#include <runner/Diagnostics.hpp>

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
    /// BRunner's log feed, and the categories bJIT and bKRNL log: those --log shows on standard error
    /// (Diagnostics), with those the feed's readers ask for. Its lines are kept in a ring of Capacity, each
    /// slot's text reused, so that what it holds stays bounded and a burst of lines allocates nothing once the
    /// ring has filled. One while bRunner runs, which bRunner's own lines reach through PublishLine.
    class RUNNER_API LogControl final : public LogFeed
    {
    public:
        static constexpr std::size_t Capacity = 1024; ///< Number of entries retained before the oldest is reused.

        /// Publishes this ring as the process log feed.
        ///
        /// @param logOptions Terminal settings that outlive the feed.
        explicit LogControl(const Diagnostics& logOptions);
        /// Disconnects future publishers from the ring.
        ~LogControl();
        /// Prevents copying the live service and its registrations.
        LogControl(const LogControl&) = delete;
        /// Prevents copying the live service and its registrations.
        LogControl& operator=(const LogControl&) = delete;

        /// Routes diagnostics through the current translation engine.
        ///
        /// @param guestMachine Active machine or null before its destruction.
        void Attach(bjit::guest::Machine* guestMachine);
        /// Applies the active categories to the console kernel.
        ///
        /// @param guestKernel Active kernel or null before its destruction.
        void Attach(bkrnl::Kernel* guestKernel);

        /// Routes translation messages according to independent terminal and reader masks.
        ///
        /// @return A callback borrowing this control.
        bjit::LogSink JITSink();
        /// Routes kernel messages and always retains debug output and diagnostics.
        ///
        /// @return A callback borrowing this control.
        bkrnl::LogSink KernelSink();
        /// Combines terminal and reader subscriptions.
        ///
        /// @return Translation categories to enable.
        bjit::LogCategories GetJITCategories() const noexcept;
        /// Combines terminal and reader subscriptions.
        ///
        /// @return Kernel categories to enable.
        bkrnl::LogCategories GetKernelCategories() const noexcept;

        /// Copies a message into the ring and advances the sequence.
        ///
        /// @param source Originating library or module.
        /// @param category Source-specific bit or zero.
        /// @param text Borrowed untagged message.
        void Publish(LogSource source, std::uint32_t category, std::string_view text);

        /// @copydoc LogFeed::Read
        std::uint64_t Read(std::uint64_t after, std::vector<LogEntry>& lines) const override;
        /// @copydoc LogFeed::GetLast
        std::uint64_t GetLast() const override;
        /// @copydoc LogFeed::Request
        std::uint32_t Request(std::uint32_t jit, std::uint32_t kernel) override;
        /// @copydoc LogFeed::Release
        void Release(std::uint32_t request) override;
        /// @copydoc LogFeed::GetBuiltJITCategories
        std::uint32_t GetBuiltJITCategories() const noexcept override;
        /// @copydoc LogFeed::GetBuiltKernelCategories
        std::uint32_t GetBuiltKernelCategories() const noexcept override;

    private:
        /// Category masks held by a single reader.
        struct Wanted
        {
            std::uint32_t JIT = 0;    ///< Translation categories requested by this reader.
            std::uint32_t Kernel = 0; ///< Kernel categories requested by this reader.
        };

        /// Sets the libraries' categories to --log's and the requests'.
        void Apply();

        const Diagnostics& diagnostics;                    ///< Terminal subscriptions fixed at startup.
        const std::chrono::steady_clock::time_point start; ///< Monotonic origin for entry timestamps.
        /// The categories the readers asked for, which the sinks hand to the feed.
        std::atomic<std::uint32_t> fedJIT = 0;
        std::atomic<std::uint32_t> fedKernel = 0; ///< Union of reader subscriptions observed by the kernel sink.

        mutable std::mutex linesMutex;        ///< Serializes publication and snapshots of the ring.
        std::array<LogEntry, Capacity> lines; ///< Retained entries indexed by sequence modulo capacity.
        std::uint64_t last = 0;               ///< Newest sequence or zero before the first publication.

        std::mutex requestMutex;                  ///< Serializes subscriptions and library attachment.
        std::map<std::uint32_t, Wanted> requests; ///< Active subscriptions indexed by the handles given to readers.
        std::uint32_t nextRequest = 1;            ///< Next token to issue to a subscriber.
        bjit::guest::Machine* machine = nullptr;  ///< Translation engine receiving category changes while attached.
        bkrnl::Kernel* kernel = nullptr;          ///< Console kernel receiving category changes while attached.
    };
}
