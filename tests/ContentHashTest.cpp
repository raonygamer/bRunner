#include "Check.hpp"

#include <runner/nv2a/ContentHash.hpp>
#include <runner/nv2a/MemoryWatch.hpp>

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace runner::tests
{
    namespace
    {
        /// Exercise page sharing with the same write marks as translated title stores.
        const TestCase SharedPages("Resource boundaries ignore adjacent writes and detect changes to any covered byte", []
        {
            using nv2a::MemoryWatch;
            bjit::guest::Machine machine;
            constexpr auto Base = MemoryWatch::PhysicalWindow;
            constexpr auto Size = MemoryWatch::PhysicalSize;
            const auto memory = machine.ReserveMemory(Base, Base + Size, Size);
            if (!memory || *memory != Base || !machine.CommitMemory(Base, 3 * 4096))
            {
                RUNNER_CHECK(false);
                return;
            }
            MemoryWatch watch;
            MemoryWatch::RangeState range;
            MemoryWatch::RangeState overlap;
            constexpr auto Start = Base + 4090;
            constexpr auto Length = 4096 + 10;
            RUNNER_CHECK(watch.IsChanged(Start, Length, range));
            RUNNER_CHECK(watch.Attach(machine));
            RUNNER_CHECK(watch.IsChanged(Start, Length, range));
            RUNNER_CHECK(!watch.IsChanged(Start, Length, range));
            RUNNER_CHECK(range.First.Bytes.empty() && range.Last.Bytes.empty());
            RUNNER_CHECK(watch.IsChanged(Start, 4, overlap));
            bjit::guest::Store<std::uint8_t>(Start - 1, 1);
            bjit::guest::Store<std::uint8_t>(Start + Length, 1);
            RUNNER_CHECK(!watch.IsChanged(Start, Length, range));
            RUNNER_CHECK(!watch.IsChanged(Start, 4, overlap));
            RUNNER_CHECK(range.First.Bytes.size() == 6 && range.Last.Bytes.size() == 4);
            bjit::guest::Store<std::uint8_t>(Start, 2);
            RUNNER_CHECK(watch.IsChanged(Start, 4, overlap));
            RUNNER_CHECK(watch.IsChanged(Start, Length, range));
            bjit::guest::Store<std::uint8_t>(Start, 2);
            RUNNER_CHECK(!watch.IsChanged(Start, Length, range));
            bjit::guest::Store<std::uint8_t>(Start + Length - 1, 3);
            RUNNER_CHECK(watch.IsChanged(Start, Length, range));
            RUNNER_CHECK(!watch.IsChanged(Start, 4, overlap));
            bjit::guest::Store<std::uint8_t>(Start + 10, 4);
            RUNNER_CHECK(watch.IsChanged(Start, Length, range));
            RUNNER_CHECK(watch.IsChanged(Start, 5, overlap));
            RUNNER_CHECK(overlap.First.Bytes.empty());
            bjit::guest::Store<std::uint8_t>(Start + 4, 5);
            RUNNER_CHECK(watch.IsChanged(Start, 5, overlap));
            RUNNER_CHECK(!watch.IsChanged(Start, 5, overlap));
            RUNNER_CHECK(watch.IsChanged(Start + 1, 5, overlap));
        });

        const TestCase ContentHashPaths("Content hashes agree on every path the processor runs, and see each change", []
        {
            std::vector<std::byte> bytes(70000);
            for (std::size_t i = 0; i < bytes.size(); i++)
            {
                bytes[i] = static_cast<std::byte>(i * 131 ^ i >> 5);
            }
            // Every size around a stripe and its words, then sizes spread across the buffer,
            // from an odd offset.
            std::vector<std::size_t> sizes;
            for (std::size_t size = 0; size <= 600; size++)
            {
                sizes.push_back(size);
            }
            for (std::size_t size = 601; size < bytes.size() - 3; size += 997)
            {
                sizes.push_back(size);
            }
            for (const nv2a::HashPath path : { nv2a::HashPath::AVX2, nv2a::HashPath::AVX512 })
            {
                if (!nv2a::HashPathSupported(path))
                {
                    continue;
                }
                for (const std::size_t size : sizes)
                {
                    RUNNER_CHECK(nv2a::HashContents(bytes.data() + 3, size, path) == nv2a::HashContents(bytes.data() + 3, size, nv2a::HashPath::Scalar));
                }
            }
            RUNNER_CHECK(nv2a::HashContents(bytes.data(), 4096) == nv2a::HashContents(bytes.data(), 4096, nv2a::HashPath::Scalar));
            // A changed bit, anywhere in a page, changes the hash.
            const std::uint64_t original = nv2a::HashContents(bytes.data(), 4096);
            for (std::size_t i = 0; i < 4096; i += 61)
            {
                bytes[i] ^= std::byte{ 0x10 };
                RUNNER_CHECK(nv2a::HashContents(bytes.data(), 4096) != original);
                bytes[i] ^= std::byte{ 0x10 };
            }
            // So does swapping two words a stripe apart, which the same lane takes.
            std::swap(bytes[8], bytes[8 + 256]);
            RUNNER_CHECK(nv2a::HashContents(bytes.data(), 4096) != original);
        });
    }
}
