#pragma once

#include <runner/nv2a/MethodDecoder.hpp>

/// Shared push-buffer decoding for the GPU and scalar method sinks.
namespace runner::nv2a::packets
{
    /// Decodes complete packets in order. An increasing run can be consumed as a
    /// whole. Otherwise each method, including wraps, is dispatched individually.
    ///
    /// @tparam Sink A method sink.
    /// @tparam Store A receiver of increasing method runs.
    /// @param words The push buffer's method headers and values.
    /// @param sink Receives individual methods.
    /// @param store Accepts a subchannel, first method and values. False leaves the run to @p sink.
    /// @return The consumed prefix and whether an unsupported header stopped decoding.
    template <typename Sink, typename Store>
    DecodeResult Decode(std::span<const std::uint32_t> words, Sink& sink, Store store)
    {
        // The count occupies bits 18–28, the subchannel 13–15 and the method 2–12.
        // Bit 30 repeats the method. Other encodings include jumps, calls and returns.
        constexpr std::uint32_t KindMask = 0xE0030003;
        constexpr std::uint32_t Increasing = 0;
        constexpr std::uint32_t NonIncreasing = 0x40000000;
        DecodeResult result;
        std::size_t position = 0;
        while (position < words.size())
        {
            const std::uint32_t header = words[position];
            const std::uint32_t kind = header & KindMask;
            if (kind != Increasing && kind != NonIncreasing)
            {
                result.Unsupported = true;
                break;
            }
            const std::uint32_t count = header >> 18 & 0x7FF;
            if (words.size() - position - 1 < count)
            {
                break;
            }
            const std::uint32_t subchannel = header >> 13 & 7;
            const std::uint32_t method = header & 0x1FFC;
            const auto values = words.subspan(position + 1, count);
            position += 1 + count;
            if (count > 1 && kind == Increasing && store(subchannel, method, values))
            {
                continue;
            }
            const std::uint32_t step = kind == Increasing ? 4 : 0;
            for (std::uint32_t i = 0; i < count; i++)
            {
                sink.Method(subchannel, (method + i * step) & 0x1FFC, values[i]);
            }
        }
        result.Consumed = position;
        return result;
    }
}
