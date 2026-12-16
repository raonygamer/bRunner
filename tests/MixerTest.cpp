#include "Check.hpp"

#include <runner/apu/ADPCM.hpp>
#include <runner/apu/Mixer.hpp>

#include <bjit/guest/Machine.hpp>

#include <cmath>
#include <cstring>
#include <vector>

namespace runner::tests
{
    namespace
    {
        // Title memory for sample data, which the mixer reads where the title put it.
        struct SampleMemory
        {
            bjit::guest::Machine Machine;
            bjit::guest::Address Base = 0;

            explicit SampleMemory(std::uint32_t size)
            {
                const auto reserved = Machine.ReserveMemory(0x10000000, 0x20000000, size);
                if (reserved && Machine.CommitMemory(*reserved, size))
                {
                    Base = *reserved;
                }
            }
        };

        struct Played final : apu::PacketListener
        {
            std::vector<apu::VoiceID> Voices;

            void PacketPlayed(apu::VoiceID voice) override
            {
                Voices.push_back(voice);
            }
        };

        // Renders frames of stereo.
        std::vector<float> RenderStereo(apu::Mixer& mixer, std::uint32_t frames)
        {
            std::vector<float> out(std::size_t(frames) * 2);
            mixer.Render(out, 2);
            return out;
        }

        const TestCase ADPCMBlock("An Xbox ADPCM block decodes as IMA ADPCM", []
        {
            // A mono block: first sample 1000, step index 0, then codes of 7 rise and of 0 hold.
            std::uint8_t block[36] = { 0xE8, 0x03, 0, 0 };
            std::memset(block + 4, 0x77, 4);
            std::int16_t frames[65] = {};
            apu::DecodeADPCMBlock(block, 1, frames);
            RUNNER_CHECK(frames[0] == 1000);
            // Step 7: 7/8 + 7/4 + 7/2 + 7 -> 0 + 1 + 3 + 7 = 11.
            RUNNER_CHECK(frames[1] == 1011);
            RUNNER_CHECK(frames[8] > frames[7]);
            // Code 0 adds step / 8 and lowers the index, so the rest keeps rising, more slowly.
            bool rising = true;
            for (int i = 9; i < 65; i++)
            {
                rising &= frames[i] >= frames[i - 1];
            }
            RUNNER_CHECK(rising);
            RUNNER_CHECK(frames[64] - frames[63] < frames[9] - frames[8]);
        });

        const TestCase BufferPlays("A 2D buffer plays on the front pair and stops at its end", []
        {
            SampleMemory memory(0x1000);
            RUNNER_CHECK(memory.Base != 0);
            if (!memory.Base)
            {
                return;
            }
            // 100 frames of mono 16-bit at half scale.
            for (std::uint32_t i = 0; i < 100; i++)
            {
                bjit::guest::Store<std::int16_t>(memory.Base + i * 2, 16384);
            }
            apu::Mixer mixer;
            {
                const auto lock = mixer.Lock();
                apu::Voice& voice = mixer.AddVoice(1);
                voice.Data = memory.Base;
                voice.Bytes = voice.PlayLength = voice.LoopLength = 200;
                voice.Playing = true;
            }
            const std::vector<float> out = RenderStereo(mixer, 200);
            RUNNER_CHECK(std::fabs(out[0] - 0.5f) < 1e-3f && std::fabs(out[1] - 0.5f) < 1e-3f);
            RUNNER_CHECK(out[2 * 150] == 0 && out[2 * 150 + 1] == 0);
            const auto lock = mixer.Lock();
            RUNNER_CHECK(!mixer.FindVoice(1)->Playing);
        });

        /// Supplies a short high-rate prefix for one voice, leaving its neighbour untouched.
        struct Replacement final : apu::VoiceSource
        {
            /// Frames at the mix rate.
            std::array<float, 3> Samples = { 0.125f, 0.25f, 0.375f };

            /// @param id Voice to inspect.
            /// @param step Original cursor increment.
            /// @return Three samples only at the expected playback rate.
            std::span<const float> RenderVoice(apu::VoiceID id, const apu::Voice&, double step, std::uint32_t) noexcept override
            {
                if (id == 1 && std::abs(step - 2.0 / 3) < 1e-8)
                    return Samples;
                return {};
            }
        };

        /// Provider lifetime, source timing and per-voice fallback are independent.
        const TestCase VoiceReplacement("High-rate replacement preserves 32 kHz cursor and other voices", []
        {
            SampleMemory memory(0x1000);
            RUNNER_CHECK(memory.Base != 0);
            if (!memory.Base)
                return;
            for (unsigned i = 0; i < 64; ++i)
                bjit::guest::Store<std::int16_t>(memory.Base + 2 * i, 4096);
            Replacement source;
            apu::Mixer mixer;
            for (unsigned id : { 1u, 2u })
            {
                auto& voice = mixer.AddVoice(id);
                voice.Data = memory.Base;
                voice.Bytes = voice.PlayLength = voice.LoopLength = 128;
                voice.Format.Rate = 32000;
                voice.Playing = true;
            }
            RUNNER_CHECK(mixer.SetVoiceSource(nullptr, &source));
            RUNNER_CHECK(!mixer.SetVoiceSource(nullptr, &source));
            const auto out = RenderStereo(mixer, 48);
            RUNNER_CHECK(std::abs(out[2] - 0.375f) < 0.0001f);
            RUNNER_CHECK(std::abs(out[4] - 0.5f) < 0.0001f);
            RUNNER_CHECK(std::abs(out[6] - 0.25f) < 0.0001f);
            RUNNER_CHECK(std::abs(mixer.FindVoice(1)->Position - 32.0) < 0.0001);
            RUNNER_CHECK(mixer.SetVoiceSource(&source, nullptr));
            RUNNER_CHECK(std::abs(RenderStereo(mixer, 4)[2] - 0.25f) < 0.0001f);
        });

        const TestCase StreamPackets("A stream plays its packets in order and reports each", []
        {
            SampleMemory memory(0x1000);
            if (!memory.Base)
            {
                RUNNER_CHECK(memory.Base != 0);
                return;
            }
            Played played;
            apu::Mixer mixer;
            {
                const auto lock = mixer.Lock();
                mixer.SetPacketListener(&played);
                apu::Voice& voice = mixer.AddVoice(7);
                voice.Stream = true;
                voice.Active = true;
                voice.Packets.push_back({ memory.Base, 64 * 2 });
                voice.Packets.push_back({ memory.Base + 0x100, 64 * 2 });
            }
            static_cast<void>(RenderStereo(mixer, 100));
            RUNNER_CHECK(played.Voices.size() == 1 && played.Voices[0] == 7);
            static_cast<void>(RenderStereo(mixer, 100));
            RUNNER_CHECK(played.Voices.size() == 2);
            const auto lock = mixer.Lock();
            RUNNER_CHECK(mixer.FindVoice(7)->Packets.empty());
        });

        const TestCase SurroundFold("A 5.1 mix folds to stereo as the console's downmix", []
        {
            SampleMemory memory(0x1000);
            if (!memory.Base)
            {
                RUNNER_CHECK(memory.Base != 0);
                return;
            }
            for (std::uint32_t i = 0; i < 64; i++)
            {
                bjit::guest::Store<std::int16_t>(memory.Base + i * 2, 8192);
            }
            apu::Mixer mixer;
            {
                const auto lock = mixer.Lock();
                apu::Voice& voice = mixer.AddVoice(1);
                voice.Data = memory.Base;
                voice.Bytes = voice.PlayLength = voice.LoopLength = 128;
                voice.Playing = true;
                // The centre alone, at full volume.
                voice.BinCount = 1;
                voice.Bins[0] = apu::Centre;
            }
            const std::vector<float> out = RenderStereo(mixer, 16);
            RUNNER_CHECK(std::fabs(out[0] - 0.25f * 0.707f) < 1e-3f);
            RUNNER_CHECK(std::fabs(out[1] - 0.25f * 0.707f) < 1e-3f);
        });
    }
}
