#pragma once

#include <runner/Export.hpp>

#include <bjit/guest/Machine.hpp>
#include <bjit/guest/Memory.hpp>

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

        // What changed compares a range with: as it was when last compared.
        struct RangeState
        {
            // The latest generation of the pages wholly in the range, and of its first and
            // last pages, with hashes of the range's share of those two.
            std::uint64_t Inside = ~std::uint64_t{ 0 };
            std::uint64_t First = ~std::uint64_t{ 0 };
            std::uint64_t Last = ~std::uint64_t{ 0 };
            std::uint64_t FirstHash = 0;
            std::uint64_t LastHash = 0;
        };

        // Starts tracking the physical window's writes. False where the host cannot.
        bool attach(bjit::guest::Machine& recompiler);

        bool tracking() const noexcept
        {
            return m_Recompiler != nullptr;
        }

        // Whether [address, address + size) may have changed since state was last compared
        // with it, which it now holds. Always, without tracking or outside the window.
        bool changed(bjit::guest::Address address, std::size_t size, RangeState& state);

    private:
        static constexpr std::uint32_t PageSize = 0x1000;

        // Takes the writes to the range's pages since last taken. False where it cannot.
        bool take(bjit::guest::Address address, std::size_t size);
        // The latest generation of pages first to last, both included.
        std::uint64_t latest(std::size_t first, std::size_t last) const noexcept;
        // Whether a page's generation moved from known, and then the range's share of it,
        // [address, address + size), from hash; both are updated.
        bool pageChanged(std::size_t page, bjit::guest::Address address, std::size_t size, std::uint64_t& known, std::uint64_t& hash) const noexcept;

        bjit::guest::Machine* m_Recompiler = nullptr;
        // Each page's generation, from the window's start.
        std::vector<std::uint64_t> m_Pages;
        std::uint64_t m_Clock = 0;
        std::vector<bjit::guest::AddressRange> m_Written;
    };
}
