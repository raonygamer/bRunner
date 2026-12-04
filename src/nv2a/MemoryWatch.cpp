#include "nv2a/MemoryWatch.hpp"

#include "Log.hpp"

#include <algorithm>
#include <cstring>

namespace blackout::nv2a
{
    namespace
    {
        // A fast hash of a few kilobytes, eight bytes at a time.
        std::uint64_t hashBytes(const std::byte* bytes, std::size_t size) noexcept
        {
            std::uint64_t hash = 0xCBF29CE484222325ull ^ size;
            std::size_t i = 0;
            for (; i + 8 <= size; i += 8)
            {
                std::uint64_t word;
                std::memcpy(&word, bytes + i, 8);
                hash = (hash ^ word) * 0x100000001B3ull;
                hash ^= hash >> 29;
            }
            for (; i < size; i++)
            {
                hash = (hash ^ static_cast<std::uint64_t>(bytes[i])) * 0x100000001B3ull;
            }
            return hash;
        }
    }

    bool MemoryWatch::attach(bjit::Recompiler& recompiler)
    {
        if (auto tracked = recompiler.trackTitleWrites(PhysicalWindow, PhysicalSize); !tracked)
        {
            logLine("nv2a: title memory is checked for changes by its contents: {}", tracked.error().Message);
            return false;
        }
        m_Recompiler = &recompiler;
        m_Pages.assign(PhysicalSize / PageSize, 0);
        return true;
    }

    bool MemoryWatch::take(bjit::Address address, std::size_t size)
    {
        if (!m_Recompiler || address < PhysicalWindow || address - PhysicalWindow + std::uint64_t(size) > PhysicalSize || size == 0)
        {
            return false;
        }
        m_Written.clear();
        if (!m_Recompiler->takeTitleWrites(address, static_cast<std::uint32_t>(size), m_Written))
        {
            return false;
        }
        // The writes taken now share one generation, newer than any before.
        if (!m_Written.empty())
        {
            ++m_Clock;
            for (const bjit::AddressRange& range : m_Written)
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

    bool MemoryWatch::pageChanged(std::size_t page, bjit::Address address, std::size_t size, std::uint64_t& known, std::uint64_t& hash) const noexcept
    {
        if (m_Pages[page] == known)
        {
            return false;
        }
        known = m_Pages[page];
        const std::uint64_t current = hashBytes(bjit::toPointer<const std::byte>(address), size);
        const bool changed = current != hash;
        hash = current;
        return changed;
    }

    bool MemoryWatch::changed(bjit::Address address, std::size_t size, RangeState& state)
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
            changed |= pageChanged(last, static_cast<bjit::Address>(PhysicalWindow + lastStart), static_cast<std::size_t>(end - lastStart), state.Last, state.LastHash);
        }
        return changed;
    }
}
