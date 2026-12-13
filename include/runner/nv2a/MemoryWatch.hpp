#pragma once

#include <runner/Export.hpp>

#include <bjit/guest/Machine.hpp>
#include <bjit/guest/Memory.hpp>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace runner::nv2a
{
    // Which pages of the console's physical memory the title wrote, as bJIT tracks them, so
    // that the layer's copies of title data are made again only when it changes. Each page
    // keeps the generation it was last seen written in, so that any number of copies of
    // overlapping memory can ask, each when it needs to.
    //
    // Pages are coarser than the title's data: the first and last pages of a range are
    // often shared with data the title rewrites every frame. Writes to those pages are
    // checked against the contents of the range's share of them; writes to its own pages
    // are changes.
    //
    // Not thread-safe: the layer's calls are serialized.
    class RUNNER_API MemoryWatch
    {
    public:
        // Where contiguous memory is mapped, at its physical address above this, and the
        // most of it a console has.
        static constexpr bjit::guest::Address PhysicalWindow = 0x80000000;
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

        // Starts tracking the physical window's writes. False where the host cannot.
        bool Attach(bjit::guest::Machine& guestMachine);

        bool IsTracking() const noexcept
        {
            return machine != nullptr;
        }

        // Whether [address, address + size) may have changed since state was last compared
        // with it, which it now holds. Always, without tracking or outside the window.
        bool IsChanged(bjit::guest::Address address, std::size_t size, RangeState& state);

    private:
        static constexpr std::uint32_t PageSize = 0x1000;

        // Takes the writes to the range's pages since last taken. False where it cannot.
        bool Take(bjit::guest::Address address, std::size_t size);
        // The latest generation of pages first to last, both included.
        std::uint64_t Latest(std::size_t first, std::size_t last) const noexcept;
        /// Checks only the resource's share of a written page.
        /// @param page Physical page index.
        /// @param address First byte of the resource on this page.
        /// @param size Number of resource bytes on this page.
        /// @param edge Previous observation of these bytes, updated on a write.
        /// @return True on first observation or a content change.
        bool IsPageChanged(std::size_t page, bjit::guest::Address address, std::size_t size, RangeState::Edge& edge) const;

        bjit::guest::Machine* machine = nullptr;
        // Each page's generation, from the window's start.
        std::vector<std::uint64_t> pages;
        std::uint64_t clock = 0;
        std::vector<bjit::guest::AddressRange> written;
    };
}
