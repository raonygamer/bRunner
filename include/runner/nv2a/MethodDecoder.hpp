#pragma once

#include <runner/Export.hpp>

#include <cstddef>
#include <cstdint>
#include <span>

namespace runner::nv2a
{
    /// Receives the methods a push buffer holds, one value at a time.
    class MethodSink
    {
    public:
        /// Applies a single method in push-buffer order.
        /// @param subchannel Subchannel selected by the packet.
        /// @param method Byte offset in method space.
        /// @param value Data word to write.
        virtual void Method(std::uint32_t subchannel, std::uint32_t method, std::uint32_t value) = 0;

    protected:
        /// Leaves destruction to the concrete sink that owns the decoded state.
        ~MethodSink() = default;
    };

    /// How much of a push buffer could be processed.
    struct DecodeResult
    {
        /// Number of words consumed, excluding an incomplete trailing packet.
        std::size_t Consumed = 0;
        /// True if decoding stopped at an unsupported header, including a jump or call.
        bool Unsupported = false;
    };

    /// Delivers successive or repeated methods to a scalar consumer.
    /// @param words Push-buffer headers and data in submission order.
    /// @param sink Consumer receiving each method in every complete packet.
    /// @return The consumed prefix and whether an unsupported header followed it.
    RUNNER_API DecodeResult DecodeMethods(std::span<const std::uint32_t> words, MethodSink& sink);
}
