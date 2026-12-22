#include "Check.hpp"

#include <runner/apu/ADPCM.hpp>
#include <runner/apu/Mixer.hpp>
#include <runner/dsound/DirectSound.hpp>

#include <bjit/guest/Machine.hpp>

#include <algorithm>
#include <array>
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

        /// The game submits listener properties every frame, even in a stationary room.
        const TestCase ReverbRefresh("Repeated listener settings preserve the room response", []
        {
            constexpr apu::Reverb::Listener Room = { { -1000, -100, 0, 1.49f, 0.83f, -2602, 0.007f, 200, 0.011f, 100, 100, 5000 } };
            apu::Reverb steady;
            apu::Reverb refreshed;
            steady.Set(Room);
            refreshed.Set(Room);
            const auto render = [](apu::Reverb& effect)
            {
                std::array<float, 1600> send{};
                send.front() = 1.f;
                std::vector<float> out(send.size() * apu::SpeakerCount);
                effect.Run(send, out);
                return out;
            };
            const auto audible = [](const std::vector<float>& out)
            {
                return std::ranges::any_of(out, [](float value)
                {
                    return std::abs(value) > 0.001f;
                });
            };
            const auto first = render(steady);
            RUNNER_CHECK(first == render(refreshed));
            RUNNER_CHECK(audible(first));
            refreshed.Set(Room);
            RUNNER_CHECK(render(steady) == render(refreshed));

            auto muted = Room;
            muted.Values[0] = -10000;
            refreshed.Set(muted);
            refreshed.Set(muted);
            static_cast<void>(render(refreshed));
            RUNNER_CHECK(!audible(render(refreshed)));
            refreshed.Set(Room);
            RUNNER_CHECK(audible(render(refreshed)));
        });

        const TestCase SampleRegions("DirectSound accepts only complete regions inside a sample bank", []
        {
            constexpr dsound::SampleBank Bank{ dsound::SampleBank::Start, 12 * 86400 };
            RUNNER_CHECK(Bank.Contains(Bank.Data, Bank.Bytes));
            RUNNER_CHECK(Bank.Contains(Bank.Data + 11 * 86400, 86400));
            RUNNER_CHECK(!Bank.Contains(Bank.Data - 1, 1));
            RUNNER_CHECK(!Bank.Contains(Bank.Data, 0));
            RUNNER_CHECK(!Bank.Contains(Bank.Data + Bank.Bytes, 1));
            RUNNER_CHECK(!Bank.Contains(Bank.Data + 1, Bank.Bytes));
            RUNNER_CHECK(!Bank.Contains(Bank.Data + 1, 0xffffffff));
        });

        /// BLACK submits offsets relative to its shared buffer even for separately mapped PCM.
        const TestCase ExternalPCM("A sample bank plays above the physical window without aliasing title PCM", []
        {
            using dsound::SampleBank;
            bjit::guest::Machine machine;
            constexpr bjit::guest::Address Physical = 0x80000000;
            constexpr std::uint32_t Size = 12 * 86400;
            const auto shared = machine.ReserveMemoryAt(Physical, 64u << 20);
            const auto extra = machine.ReserveMemory(SampleBank::Start, SampleBank::Limit, Size);
            if (!shared || !extra || !machine.CommitMemory(*shared, 4096) || !machine.CommitMemory(*extra, Size))
            {
                RUNNER_CHECK(false);
                return;
            }
            bjit::guest::Store<std::int16_t>(*shared, -16384);
            bjit::guest::Store<std::int16_t>(*extra, 16384);
            apu::Mixer mixer;
            {
                const auto lock = mixer.Lock();
                auto& voice = mixer.AddVoice(1);
                voice.Data = *shared;
                voice.Bytes = 4096;
                voice.PlayStart = *extra - *shared;
                voice.PlayLength = voice.LoopLength = 86400;
                voice.Playing = true;
            }
            const auto out = RenderStereo(mixer, 1);
            RUNNER_CHECK(std::fabs(out.front() - 0.5f) < 1e-3f);
            RUNNER_CHECK(bjit::guest::Load<std::int16_t>(*shared) == -16384);
        });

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

        const TestCase HFFilterLevel("An HF filter lowers its reference frequency by its level and passes DC", []
        {
            apu::HFFilter filter;
            filter.Set(-600, 5000, 48000);
            RUNNER_CHECK(filter.IsEnabled());
            // Steady state of a 5 kHz sine: 10^(-600 / 2000) of its amplitude, within the pole's rounding.
            constexpr double Pi = 3.14159265358979323846;
            double in = 0;
            double out = 0;
            for (int i = 0; i < 48000; i++)
            {
                const float x = float(std::sin(2 * Pi * 5000 * i / 48000));
                const float y = filter.Run(x, 0);
                if (i >= 4800)
                {
                    in += x * x;
                    out += y * y;
                }
            }
            RUNNER_CHECK(std::fabs(std::sqrt(out / in) - std::pow(10.0, -0.3)) < 0.01);
            filter.Reset();
            float y = 0;
            for (int i = 0; i < 4800; i++)
            {
                y = filter.Run(0.5f, 1);
            }
            RUNNER_CHECK(std::fabs(y - 0.5f) < 1e-4f);
            filter.Set(0, 5000, 48000);
            RUNNER_CHECK(!filter.IsEnabled() && filter.Run(0.25f, 0) == 0.25f);
        });

        const TestCase HorizontalDistance("A 3D voice's distance leaves height out, as the library's does", []
        {
            apu::Voice voice;
            voice.Is3D = true;
            apu::Listener3D listener;
            voice.Position3D[1] = 100;
            RUNNER_CHECK(apu::PlaceVoice(voice, listener, false, false).Attenuation == 1);
            voice.Position3D[0] = 30;
            voice.Position3D[2] = 40;
            RUNNER_CHECK(std::fabs(apu::PlaceVoice(voice, listener, false, false).Attenuation - 1.0f / 50) < 1e-6f);
            // The rolloff factors scale the inverse law: 1 / (1 + 2 (50 - 1)).
            listener.RolloffFactor = 2;
            RUNNER_CHECK(std::fabs(apu::PlaceVoice(voice, listener, false, false).Attenuation - 1.0f / 99) < 1e-6f);
        });

        const TestCase VoiceReuse("A reused 3D voice starts at the new position on its first sample", []
        {
            SampleMemory memory(0x1000);
            RUNNER_CHECK(memory.Base != 0);
            if (!memory.Base)
                return;
            for (std::uint32_t i = 0; i < 128; ++i)
                bjit::guest::Store<std::int16_t>(memory.Base + i * 2, 16384);

            apu::Mixer mixer;
            const auto start = [&](float side)
            {
                const auto lock = mixer.Lock();
                auto* voice = mixer.FindVoice(1);
                if (!voice)
                    voice = &mixer.AddVoice(1);
                voice->Data = memory.Base;
                voice->Bytes = voice->PlayLength = 256;
                voice->Is3D = true;
                voice->Position3D[0] = side;
                voice->BinCount = 2;
                voice->Bins = { 6, 7 }; // Left and right crosstalk bins.
                voice->Position = 0;
                voice->ResetPlayback();
                voice->Playing = true;
            };
            start(1.f);
            const auto right = RenderStereo(mixer, 64);
            start(-1.f);
            const auto left = RenderStereo(mixer, 64);
            RUNNER_CHECK(right[0] != left[0] || right[1] != left[1]);
            start(1.f);
            RUNNER_CHECK(RenderStereo(mixer, 64) == right);
        });

        const TestCase DopplerShift("A 3D voice leaving at half the speed of sound plays an octave down", []
        {
            SampleMemory memory(0x1000);
            if (!memory.Base)
            {
                RUNNER_CHECK(memory.Base != 0);
                return;
            }
            apu::Mixer mixer;
            {
                const auto lock = mixer.Lock();
                apu::Voice& voice = mixer.AddVoice(1);
                voice.Data = memory.Base;
                voice.Bytes = voice.PlayLength = voice.LoopLength = 0x800;
                voice.Playing = true;
                voice.Is3D = true;
                voice.Position3D[2] = 10;
                voice.Velocity3D[2] = 171;
                // The listener's own motion counts against the voice's.
                mixer.GetListener().Velocity[2] = -171;
                mixer.GetListener().DopplerFactor = 0.5f;
            }
            static_cast<void>(RenderStereo(mixer, 100));
            const auto lock = mixer.Lock();
            const apu::Voice& voice = *mixer.FindVoice(1);
            RUNNER_CHECK(std::fabs(voice.Position - 50.0) < 1e-6);
            RUNNER_CHECK(apu::PlaceVoice(voice, mixer.GetListener(), false, false).Doppler == -4096);
        });

        const TestCase PathLossLevel("A path loss lowers a voice's level and keeps its DC", []
        {
            SampleMemory memory(0x1000);
            if (!memory.Base)
            {
                RUNNER_CHECK(memory.Base != 0);
                return;
            }
            for (std::uint32_t i = 0; i < 0x400; i++)
            {
                bjit::guest::Store<std::int16_t>(memory.Base + i * 2, 16384);
            }
            apu::Mixer mixer;
            {
                const auto lock = mixer.Lock();
                apu::Voice& voice = mixer.AddVoice(1);
                voice.Data = memory.Base;
                voice.Bytes = voice.PlayLength = voice.LoopLength = 0x800;
                voice.Playing = true;
                voice.Looping = true;
                RUNNER_CHECK(!mixer.SetPathLoss(2, {}));
                RUNNER_CHECK(mixer.SetPathLoss(1, { .Level = -600, .HFLevel = -2000, .HFReference = 5000 }));
            }
            // The first block ramps to the new level; the second holds it.
            static_cast<void>(RenderStereo(mixer, 256));
            const std::vector<float> out = RenderStereo(mixer, 256);
            RUNNER_CHECK(std::fabs(out[2 * 255] - 0.5f * std::pow(10.0f, -0.3f)) < 1e-3f);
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
