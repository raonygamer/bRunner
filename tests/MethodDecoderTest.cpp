#include "nv2a/MethodDecoder.hpp"
#include "Check.hpp"

#include <runner/nv2a/Kelvin.hpp>
#include <runner/nv2a/MethodDecoder.hpp>

#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <tuple>
#include <vector>

namespace runner::tests
{
    namespace
    {
        constexpr std::uint32_t Increasing(std::uint32_t subchannel, std::uint32_t method, std::uint32_t count)
        {
            return count << 18 | subchannel << 13 | method;
        }

        constexpr std::uint32_t NonIncreasing(std::uint32_t subchannel, std::uint32_t method, std::uint32_t count)
        {
            return 0x40000000 | Increasing(subchannel, method, count);
        }

        struct Recorder final : nv2a::MethodSink
        {
            std::vector<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t>> Methods;

            void Method(std::uint32_t subchannel, std::uint32_t method, std::uint32_t value) override
            {
                Methods.emplace_back(subchannel, method, value);
            }
        };

        const TestCase Kinds("Increasing methods step through the method space, non-increasing ones repeat", []
        {
            const std::array<std::uint32_t, 7> words = {
                Increasing(0, 0x0300, 2),
                1,
                2,
                NonIncreasing(3, 0x1818, 2),
                7,
                8,
                Increasing(0, 0x0100, 0),
            };
            Recorder recorder;
            const nv2a::DecodeResult result = nv2a::DecodeMethods(words, recorder);
            RUNNER_CHECK(result.Consumed == words.size());
            RUNNER_CHECK(!result.Unsupported);
            RUNNER_CHECK(recorder.Methods.size() == 4);
            RUNNER_CHECK(recorder.Methods[0] == std::make_tuple(0u, 0x0300u, 1u));
            RUNNER_CHECK(recorder.Methods[1] == std::make_tuple(0u, 0x0304u, 2u));
            RUNNER_CHECK(recorder.Methods[2] == std::make_tuple(3u, 0x1818u, 7u));
            RUNNER_CHECK(recorder.Methods[3] == std::make_tuple(3u, 0x1818u, 8u));
        });

        const TestCase Incomplete("A command whose data is not all there is left for later", []
        {
            const std::array<std::uint32_t, 4> words = { Increasing(0, 0x0300, 1), 5, Increasing(0, 0x0300, 3), 1 };
            Recorder recorder;
            const nv2a::DecodeResult result = nv2a::DecodeMethods(words, recorder);
            RUNNER_CHECK(result.Consumed == 2);
            RUNNER_CHECK(recorder.Methods.size() == 1);
        });

        const TestCase Jump("Decoding stops at a jump", []
        {
            const std::array<std::uint32_t, 3> words = { Increasing(0, 0x0300, 1), 5, 0x00012341 };
            Recorder recorder;
            const nv2a::DecodeResult result = nv2a::DecodeMethods(words, recorder);
            RUNNER_CHECK(result.Unsupported);
            RUNNER_CHECK(result.Consumed == 2);
        });

        // Hands decoded methods to Kelvin, as the GPU does.
        struct KelvinSink final : nv2a::MethodSink
        {
            nv2a::Kelvin State;
            int Vertices = 0;

            void Method(std::uint32_t, std::uint32_t method, std::uint32_t value) override
            {
                Vertices += State.Store(method, value) == nv2a::Kelvin::Effect::Vertex;
            }
        };

        const TestCase Loads("Kelvin loads vertex programs and constants at their load slots", []
        {
            KelvinSink sink;
            const nv2a::Kelvin& kelvin = sink.State;
            std::vector<std::uint32_t> words = {
                Increasing(0, nv2a::kelvin::SetTransformProgramLoad, 1),
                10,
                Increasing(0, nv2a::kelvin::SetTransformProgram, 8),
                1,
                2,
                3,
                4,
                5,
                6,
                7,
                8,
                Increasing(0, nv2a::kelvin::SetTransformConstantLoad, 1),
                96,
                Increasing(0, nv2a::kelvin::SetTransformConstant, 4),
            };
            for (const float value : { 1.0f, -2.0f, 0.5f, 4.0f })
            {
                words.push_back(std::bit_cast<std::uint32_t>(value));
            }
            const nv2a::DecodeResult result = nv2a::DecodeMethods(words, sink);
            RUNNER_CHECK(result.Consumed == words.size());
            RUNNER_CHECK((kelvin.GetProgram()[10] == nv2a::Kelvin::Instruction{ 1, 2, 3, 4 }));
            RUNNER_CHECK((kelvin.GetProgram()[11] == nv2a::Kelvin::Instruction{ 5, 6, 7, 8 }));
            RUNNER_CHECK((kelvin.GetConstants()[96] == nv2a::Kelvin::Vector{ 1.0f, -2.0f, 0.5f, 4.0f }));
            RUNNER_CHECK(kelvin.Value(nv2a::kelvin::SetTransformConstantLoad) == 96);
        });

        /// Compare complete banks, cursor movement, scalar side effects and the unconsumed tail.
        const TestCase PacketStores("Increasing Kelvin ranges leave the same state as individual methods", []
        {
            using namespace nv2a::kelvin;
            KelvinSink scalar;
            KelvinSink packets;
            unsigned accepted = 0;
            const auto store = [&](std::uint32_t channel, std::uint32_t method, std::span<const std::uint32_t> values)
            {
                const bool stored = channel == 0 && packets.State.StoreRange(method, values);
                accepted += stored;
                return stored;
            };
            std::vector<std::uint32_t> words;
            const auto append = [&](std::uint32_t method, std::uint32_t count)
            {
                words.push_back(Increasing(0, method, count));
                for (std::uint32_t i = 0; i < count; ++i)
                {
                    words.push_back(method + i);
                }
            };
            append(SetCombinerFactor0, 32);
            append(SetCombinerAlphaInput, 8);
            append(SetCombinerColorOutput, 9);
            append(SetVertexDataArrayFormat, Attributes);
            append(SetTransformConstant, SetTransformConstantWords);
            append(SetTransformConstant, 3);
            append(SetTransformProgram, SetTransformProgramWords);
            append(SetTransformProgram + 4, 3);
            words.insert(words.end(), { Increasing(0, SetTransformConstantLoad, 1), ConstantRegisters - 1, Increasing(0, SetTransformProgramLoad, 1), ProgramSlots - 1 });
            append(SetTransformConstant, 8);
            append(SetTransformProgram, 8);
            append(MethodSpace - 4, 2);
            words.insert(words.end(), { NonIncreasing(0, SetVertexData2S, 2), 4, 5, NonIncreasing(0, SetTransformProgram, 4), 1, 2, 3, 4, Increasing(0, SetTransformConstant, 4), 6, 7 });
            const auto expected = nv2a::DecodeMethods(words, scalar);
            const auto result = nv2a::packets::Decode(words, packets, store);
            RUNNER_CHECK(result.Consumed == expected.Consumed && result.Consumed == words.size() - 3);
            RUNNER_CHECK(!result.Unsupported && accepted == 6);
            RUNNER_CHECK(packets.Vertices == scalar.Vertices && packets.Vertices == 2);
            RUNNER_CHECK(packets.State.GetProgram() == scalar.State.GetProgram());
            RUNNER_CHECK(std::memcmp(packets.State.GetConstants().data(), scalar.State.GetConstants().data(), sizeof(scalar.State.GetConstants())) == 0);
            for (std::uint32_t method = 0; method < MethodSpace; method += 4)
            {
                RUNNER_CHECK(packets.State.Value(method) == scalar.State.Value(method));
            }
        });

        /// Versions follow the bits of complete rows, even when the same rows are reloaded.
        const TestCase PacketVersions("Identical constant packets advance the cursor without invalidating uniforms", []
        {
            using namespace nv2a::kelvin;
            nv2a::Kelvin state;
            const std::array<std::uint32_t, 8> values{ 0x80000000u, 0x7FC00001u, 0, 0, 1, 2, 3, 4 };
            const auto initial = state.GetVertexUniformGeneration();
            RUNNER_CHECK(state.StoreRange(SetTransformConstant, values));
            const auto loaded = state.GetVertexUniformGeneration();
            RUNNER_CHECK(loaded != initial);
            state.Store(SetTransformConstantLoad, 0);
            RUNNER_CHECK(state.StoreRange(SetTransformConstant, values));
            RUNNER_CHECK(state.GetVertexUniformGeneration() == loaded);
            state.Store(SetTransformConstant, 0x3F800000);
            RUNNER_CHECK(state.GetConstants()[2][0] == 1.0f);
            RUNNER_CHECK(std::memcmp(state.GetConstants().data(), values.data(), sizeof(values)) == 0);
        });

        /// Unchanged writes must still advance the load cursor and emit vertices.
        const TestCase UniformGeneration("Kelvin versions the resulting uniform bits independently of method side effects", []
        {
            using namespace nv2a::kelvin;
            nv2a::Kelvin state;
            const auto initial = state.GetVertexUniformGeneration();
            state.Store(SetTransformConstantLoad, 3);
            state.Store(SetTransformConstant + 12, 0);
            RUNNER_CHECK(state.GetVertexUniformGeneration() == initial);
            state.Store(SetTransformConstant, 0x80000000u);
            RUNNER_CHECK(std::bit_cast<std::uint32_t>(state.GetConstants()[4][0]) == 0x80000000u);
            RUNNER_CHECK(state.GetVertexUniformGeneration() != initial);
            const auto negativeZero = state.GetVertexUniformGeneration();
            state.Store(SetTransformConstant, 0x80000000u);
            RUNNER_CHECK(state.GetVertexUniformGeneration() == negativeZero);
            state.Store(SetTransformConstant, 0x7FC00001u);
            const auto nan = state.GetVertexUniformGeneration();
            RUNNER_CHECK(nan != negativeZero);
            state.Store(SetTransformConstant, 0x7FC00001u);
            RUNNER_CHECK(state.GetVertexUniformGeneration() == nan);

            for (const auto method : { SetFogParams, SetFogParams + 4, SetDiffuseColor4UB, SetVertexData4F, SetVertexData2S, SetVertexData4UB })
            {
                const auto before = state.GetVertexUniformGeneration();
                const auto effect = state.Store(method, 0x3F800001);
                const auto after = state.GetVertexUniformGeneration();
                RUNNER_CHECK(after != before);
                RUNNER_CHECK(state.Store(method, 0x3F800001) == effect);
                RUNNER_CHECK(state.GetVertexUniformGeneration() == after);
                if (method == SetVertexData2S || method == SetVertexData4UB)
                {
                    RUNNER_CHECK(effect == nv2a::Kelvin::Effect::Vertex);
                }
            }
        });

        const TestCase FixedFunction("Kelvin keeps the fixed-function matrices and viewport among the constants", []
        {
            KelvinSink sink;
            const nv2a::Kelvin& kelvin = sink.State;
            std::vector<std::uint32_t> words = { Increasing(0, nv2a::kelvin::SetModelViewMatrix + 64, 16) };
            for (int i = 0; i < 16; i++)
            {
                words.push_back(std::bit_cast<std::uint32_t>(static_cast<float>(i)));
            }
            words.push_back(Increasing(0, nv2a::kelvin::SetViewportOffset, 4));
            for (const float value : { 320.0f, 240.0f, 0.0f, 0.0f })
            {
                words.push_back(std::bit_cast<std::uint32_t>(value));
            }
            nv2a::DecodeMethods(words, sink);
            // The second model view matrix, row by row, from constant 0x10.
            RUNNER_CHECK((kelvin.GetConstants()[0x10] == nv2a::Kelvin::Vector{ 0.0f, 1.0f, 2.0f, 3.0f }));
            RUNNER_CHECK((kelvin.GetConstants()[0x13] == nv2a::Kelvin::Vector{ 12.0f, 13.0f, 14.0f, 15.0f }));
            RUNNER_CHECK((kelvin.GetConstants()[nv2a::kelvin::ViewportOffsetRow] == nv2a::Kelvin::Vector{ 320.0f, 240.0f, 0.0f, 0.0f }));
        });

        const TestCase Immediate("Writing the inline position makes an immediate-mode vertex", []
        {
            KelvinSink sink;
            std::vector<std::uint32_t> words = { Increasing(0, nv2a::kelvin::SetVertexData4UB + 3 * 4, 1), 0xFF0000FF, Increasing(0, nv2a::kelvin::SetVertexData4F, 4) };
            for (const float value : { 1.0f, 2.0f, 3.0f, 1.0f })
            {
                words.push_back(std::bit_cast<std::uint32_t>(value));
            }
            nv2a::DecodeMethods(words, sink);
            RUNNER_CHECK(sink.Vertices == 1);
            RUNNER_CHECK((sink.State.GetInlineAttributes()[3] == nv2a::Kelvin::Vector{ 1.0f, 0.0f, 0.0f, 1.0f }));
            RUNNER_CHECK((sink.State.GetInlineAttributes()[0] == nv2a::Kelvin::Vector{ 1.0f, 2.0f, 3.0f, 1.0f }));
        });
    }
}
