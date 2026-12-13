#pragma once

#include <runner/Export.hpp>

#include <bjit/guest/Machine.hpp>
#include <bjit/guest/Memory.hpp>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace runner::nv2a
{
    /// Tracks bJIT writes to physical memory so overlapping cached resources can check for changes independently.
    ///
    /// Each page records its latest observed write generation. The first and last pages often contain unrelated
    /// data updated every frame, so only the resource bytes on those pages are compared. Interior writes count as
    /// changes regardless of content.
    ///
    /// @note Serialize all access on the GPU thread. Each resource keeps its own range state.
    class RUNNER_API MemoryWatch
    {
    public:
        /// Base address added to contiguous physical offsets to locate title memory.
        static constexpr bjit::guest::Address PhysicalWindow = 0x80000000;
        /// Maximum size in bytes of the console's physical memory window.
        static constexpr std::uint32_t PhysicalSize = 128u << 20;

        /// Observations of one fixed address range, owned by its cached resource.
        struct RangeState
        {
            /// The part of a boundary page occupied by the resource.
            struct Edge
            {
                /// Last write generation compared against this resource.
                std::uint64_t Generation = Unseen;
                /// Only the first observation needs a fingerprint.
                std::uint64_t InitialHash = 0;
                /// Exact contents from the first subsequent write until the resource expires.
                std::vector<std::byte> Bytes;
            };

            /// No observations yet, distinct from an unwritten page at generation zero.
            static constexpr std::uint64_t Unseen = ~std::uint64_t{ 0 };
            bjit::guest::Address Address = 0; ///< First byte covered by these observations.
            std::size_t Size = 0;             ///< Extent of the observed range in bytes.
            /// Latest write generation of the pages between the two edges.
            std::uint64_t Inside = Unseen;
            Edge First; ///< Start of the range, or the whole range if it fits on one page.
            Edge Last;  ///< End of a range spanning multiple pages.
        };

        /// Requests write tracking for the physical window.
        ///
        /// @param guestMachine Title machine that outlives this watch.
        /// @return True if the host enabled tracking, false if callers must check contents directly.
        bool Attach(bjit::guest::Machine& guestMachine);

        /// Reports whether a machine is supplying page write observations.
        ///
        /// @return True after a successful attachment.
        bool IsTracking() const noexcept
        {
            return machine != nullptr;
        }

        /// Checks for changes since the previous observation of a byte range and updates its baseline.
        ///
        /// @param address First byte in the title's physical mapping.
        /// @param size Number of bytes to observe.
        /// @param state Per-resource history, reset when the range changes or the query fails.
        /// @return True on first observation, a possible change, an empty or out-of-window range, or unavailable
        ///         write tracking.
        bool IsChanged(bjit::guest::Address address, std::size_t size, RangeState& state);

    private:
        static constexpr std::uint32_t PageSize = 0x1000; ///< Bytes represented by one page generation.

        /// Collects pending bJIT writes to pages intersecting the range under a common generation.
        ///
        /// @param address First mapped title byte.
        /// @param size Requested byte count.
        /// @return True for a successful query even without writes, false for an empty or invalid range,
        ///         unavailable tracking or a failed query.
        bool Take(bjit::guest::Address address, std::size_t size);
        /// Finds the most recent observed write to a closed range of pages.
        ///
        /// @param first First page index in the physical window.
        /// @param last Last page index, inclusive.
        /// @return Greatest generation, or zero for an empty range.
        std::uint64_t Latest(std::size_t first, std::size_t last) const noexcept;
        /// Checks only the resource's share of a written page.
        /// @param page Physical page index.
        /// @param address First byte of the resource on this page.
        /// @param size Number of resource bytes on this page.
        /// @param edge Previous observation of these bytes, updated on a write.
        /// @return True on first observation or a content change.
        bool IsPageChanged(std::size_t page, bjit::guest::Address address, std::size_t size, RangeState::Edge& edge) const;

        /// Borrowed machine providing write observations, null without tracking.
        bjit::guest::Machine* machine = nullptr;
        /// Most recent observed write generation of each page from the window base.
        std::vector<std::uint64_t> pages;
        std::uint64_t clock = 0; ///< Generation advanced once per nonempty collection of writes.
        /// Reusable destination for the machine's written address ranges.
        std::vector<bjit::guest::AddressRange> written;
    };
}
