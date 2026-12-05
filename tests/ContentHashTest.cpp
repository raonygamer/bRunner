#include "Check.hpp"

#include <brunner/nv2a/ContentHash.hpp>

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace brunner::tests
{
    namespace
    {
        const TestCase s_ContentHashPaths("Content hashes agree on every path the processor runs, and see each change", []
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
                if (!nv2a::hashPathSupported(path))
                {
                    continue;
                }
                for (const std::size_t size : sizes)
                {
                    BRUNNER_CHECK(nv2a::hashContents(bytes.data() + 3, size, path) == nv2a::hashContents(bytes.data() + 3, size, nv2a::HashPath::Scalar));
                }
            }
            BRUNNER_CHECK(nv2a::hashContents(bytes.data(), 4096) == nv2a::hashContents(bytes.data(), 4096, nv2a::HashPath::Scalar));
            // A changed bit, anywhere in a page, changes the hash.
            const std::uint64_t original = nv2a::hashContents(bytes.data(), 4096);
            for (std::size_t i = 0; i < 4096; i += 61)
            {
                bytes[i] ^= std::byte{ 0x10 };
                BRUNNER_CHECK(nv2a::hashContents(bytes.data(), 4096) != original);
                bytes[i] ^= std::byte{ 0x10 };
            }
            // So does swapping two words a stripe apart, which the same lane takes.
            std::swap(bytes[8], bytes[8 + 256]);
            BRUNNER_CHECK(nv2a::hashContents(bytes.data(), 4096) != original);
        });
    }
}
