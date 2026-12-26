#include <runner/nv2a/MemoryWatch.hpp>

#include <runner/Log.hpp>
#include <runner/nv2a/ContentHash.hpp>

#include <algorithm>
#include <cstring>

namespace runner::nv2a
{
    bool MemoryWatch::Attach(bjit::guest::Machine& guestMachine)
    {
        if (auto tracked = guestMachine.TrackWrites(PhysicalWindow, PhysicalSize); !tracked)
        {
            LogLine("nv2a: write watch unavailable, hashing contents: {}", tracked.error().Message);
            return false;
        }
        machine = &guestMachine;
        pages.assign(PhysicalSize / PageSize, 0);
        return true;
    }

    bool MemoryWatch::Take(bjit::guest::Address address, std::size_t size)
    {
        if (!machine || address < PhysicalWindow || address - PhysicalWindow + std::uint64_t(size) > PhysicalSize || size == 0)
        {
            return false;
        }
        written.clear();
        if (!machine->TakeWrites(address, static_cast<std::uint32_t>(size), written))
        {
            return false;
        }
        // The writes taken now share one generation, newer than any before.
        if (!written.empty())
        {
            ++clock;
            for (const bjit::guest::AddressRange& range : written)
            {
                const std::uint64_t first = std::max<std::uint64_t>(range.Start, PhysicalWindow) - PhysicalWindow;
                const std::uint64_t end = std::min<std::uint64_t>(std::uint64_t(range.Start) + range.Size - PhysicalWindow, PhysicalSize);
                for (std::uint64_t page = first / PageSize; page * PageSize < end; page++)
                {
                    pages[page] = clock;
                }
            }
        }
        return true;
    }

    std::uint64_t MemoryWatch::Latest(std::size_t first, std::size_t last) const noexcept
    {
        if (first > last)
        {
            return 0;
        }
        return *std::max_element(pages.begin() + static_cast<std::ptrdiff_t>(first), pages.begin() + static_cast<std::ptrdiff_t>(last) + 1);
    }

    bool MemoryWatch::IsPageChanged(std::size_t page, bjit::guest::Address address, std::size_t size, RangeState::Edge& edge) const
    {
        if (pages[page] == edge.Generation)
        {
            return false;
        }
        const auto* bytes = bjit::guest::ToPointer<const std::byte>(address);
        if (edge.Generation == RangeState::Unseen)
        {
            // Keep no copy for pages never written again.
            edge.InitialHash = HashContents(bytes, size);
            edge.Generation = pages[page];
            return true;
        }
        if (edge.Bytes.empty())
        {
            // Compare the snapshot itself so the observation and its baseline agree.
            edge.Bytes.assign(bytes, bytes + size);
            edge.Generation = pages[page];
            return HashContents(edge.Bytes.data(), size) != edge.InitialHash;
        }
        edge.Generation = pages[page];
        if (std::memcmp(edge.Bytes.data(), bytes, size) == 0)
        {
            return false;
        }
        std::memcpy(edge.Bytes.data(), bytes, size);
        return true;
    }

    bool MemoryWatch::IsChanged(bjit::guest::Address address, std::size_t size, RangeState& state)
    {
        if (!Take(address, size))
        {
            state = {};
            return true;
        }
        if (state.Address != address || state.Size != size)
        {
            state = {};
            state.Address = address;
            state.Size = size;
        }
        const std::uint64_t start = address - PhysicalWindow;
        const std::uint64_t end = start + size;
        const std::size_t first = start / PageSize;
        const std::size_t last = (end - 1) / PageSize;
        // The pages wholly the range's; none where it spans two pages or fewer.
        const std::uint64_t inside = last > first + 1 ? Latest(first + 1, last - 1) : 0;
        bool changed = inside != state.Inside;
        state.Inside = inside;
        // The range's shares of its first and last pages, which may be the same page.
        const std::uint64_t firstEnd = std::min<std::uint64_t>(end, (first + 1) * std::uint64_t{ PageSize });
        changed |= IsPageChanged(first, address, static_cast<std::size_t>(firstEnd - start), state.First);
        if (last != first)
        {
            const std::uint64_t lastStart = last * std::uint64_t{ PageSize };
            changed |= IsPageChanged(last, static_cast<bjit::guest::Address>(PhysicalWindow + lastStart), static_cast<std::size_t>(end - lastStart), state.Last);
        }
        return changed;
    }
}
