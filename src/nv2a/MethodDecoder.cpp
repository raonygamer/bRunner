#include "MethodDecoder.hpp"

namespace runner::nv2a
{
    DecodeResult DecodeMethods(std::span<const std::uint32_t> words, MethodSink& sink)
    {
        return packets::Decode(words, sink, [](std::uint32_t, std::uint32_t, std::span<const std::uint32_t>)
        {
            return false;
        });
    }
}
