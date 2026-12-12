#include <runner/nv2a/MemoryWatch.hpp>

#include "Log.hpp"
#include <runner/nv2a/ContentHash.hpp>

#include <algorithm>

namespace runner::nv2a
{
    bool MemoryWatch::attach(bjit::guest::Machine& recompiler)
    {
        if (auto tracked = recompiler.TrackWrites(PhysicalWindow, PhysicalSize); !tracked)
        {
            logLine("nv2a: write watch unavailable, hashing contents: {}", tracked.error().Message);
            return false;
        }
        m_Recompiler = &recompiler;
        m_Pages.assign(PhysicalSize / PageSize, 0);
        return true;
    }

    bool MemoryWatch::take(bjit::guest::Address address, std::size_t size)
    {
        if (!m_Recompiler || address < PhysicalWindow || address - PhysicalWindow + std::uint64_t(size) > PhysicalSize || size == 0)
        {
            return false;
        }
        m_Written.clear();
        if (!m_Recompiler->TakeWrites(address, static_cast<std::uint32_t>(size), m_Written))
        {
            return false;
        }
        // The writes taken now share one generation, newer than any before.
        if (!m_Written.empty())
        {
            ++m_Clock;
            for (const bjit::guest::AddressRange& range : m_Written)
            {
                const std::uint64_t first = std::max<std::uint64_t>(range.Start, PhysicalWindow) - PhysicalWindow;
                const std::uint64_t end = std::min<std::uint64_t>(std::uint64_t(range.Start) + range.Size - PhysicalWindow, PhysicalSize);
                for (std::uint64_t page = first / PageSize; page * PageSize < end; page++)
                {
                    m_Pages[page] = m_Clock;
                }
            }
        }
        return true;
    }

    std::uint64_t MemoryWatch::latest(std::size_t first, std::size_t last) const noexcept
    {
        if (first > last)
        {
            return 0;
        }
        return *std::max_element(m_Pages.begin() + static_cast<std::ptrdiff_t>(first), m_Pages.begin() + static_cast<std::ptrdiff_t>(last) + 1);
    }

    bool MemoryWatch::pageChanged(std::size_t page, bjit::guest::Address address, std::size_t size, std::uint64_t& known, std::uint64_t& hash) const noexcept
    {
        if (m_Pages[page] == known)
        {
            return false;
        }
        known = m_Pages[page];
        const std::uint64_t current = hashContents(bjit::guest::ToPointer<const std::byte>(address), size);
        const bool changed = current != hash;
        hash = current;
        return changed;
    }

    bool MemoryWatch::changed(bjit::guest::Address address, std::size_t size, RangeState& state)
    {
        if (!take(address, size))
        {
            state = {};
            return true;
        }
        const std::uint64_t start = address - PhysicalWindow;
        const std::uint64_t end = start + size;
        const std::size_t first = start / PageSize;
        const std::size_t last = (end - 1) / PageSize;
        // The pages wholly the range's; none where it spans two pages or fewer.
        const std::uint64_t inside = last > first + 1 ? latest(first + 1, last - 1) : 0;
        bool changed = inside != state.Inside;
        state.Inside = inside;
        // The range's shares of its first and last pages, which may be the same page.
        const std::uint64_t firstEnd = std::min<std::uint64_t>(end, (first + 1) * std::uint64_t{ PageSize });
        changed |= pageChanged(first, address, static_cast<std::size_t>(firstEnd - start), state.First, state.FirstHash);
        if (last != first)
        {
            const std::uint64_t lastStart = last * std::uint64_t{ PageSize };
            changed |= pageChanged(last, static_cast<bjit::guest::Address>(PhysicalWindow + lastStart), static_cast<std::size_t>(end - lastStart), state.Last, state.LastHash);
        }
        return changed;
    }
}
