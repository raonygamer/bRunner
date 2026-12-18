#include <runner/apu/Mixer.hpp>

#include <runner/apu/ADPCM.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace runner::apu
{
    namespace
    {
        /// Output frames per second before conversion by the host device.
        constexpr std::uint32_t MixRate = platform::AudioOutput::Rate;
        /// The sample rate the library solves I3DL2 filters for (DSOUND 0x221145).
        constexpr float FilterRate = 48000;
        /// The voice processor's pitch range, in 4096ths of an octave from the mixer's rate (DSOUND 0x21EBA1).
        constexpr double LowestPitch = -32767.0 / 4096;
        constexpr double HighestPitch = 8191.0 / 4096; ///< Upper end of the voice processor's pitch range.

        /// Centre bin, which the I3DL2 direct path reaches along with the crosstalk bins.
        constexpr std::uint32_t CentreBin = 2;

        /// Front speaker fed by the left ear response.
        constexpr std::uint32_t CrosstalkFrontLeft = 6;
        constexpr std::uint32_t CrosstalkFrontRight = 7; ///< Front speaker fed by the right ear response.
        constexpr std::uint32_t CrosstalkBackLeft = 8;   ///< Rear speaker fed by the left ear response.
        constexpr std::uint32_t CrosstalkBackRight = 9;  ///< Rear speaker fed by the right ear response.

        /// Marks a send with no direct contribution to the speaker mix.
        constexpr std::int8_t NoSpeaker = -1;
        /// Maps console mix bins to the destinations of BLACK's DSP image.
        ///
        /// @note Effects 7–12 add bins 19–24 to the six speakers. Effects 2–6 invert bins 25 and 13–16. The title
        ///       sets the filters through IDirectSound_SetEffectData at 0xB8950.
        constexpr std::int8_t BinSpeaker[MixBinCount] = {
            FrontLeft, FrontRight, Centre, LowFrequency, BackLeft, BackRight,
            FrontLeft, FrontRight, BackLeft, BackRight,
            NoSpeaker, NoSpeaker, NoSpeaker,
            FrontRight, BackLeft, BackRight, Centre,
            NoSpeaker, NoSpeaker,
            FrontLeft, FrontRight, BackLeft, BackRight, Centre, LowFrequency,
            FrontLeft,
            NoSpeaker, NoSpeaker, NoSpeaker, NoSpeaker, NoSpeaker, NoSpeaker
        };
        /// Mask of destinations where the DSP inverts polarity.
        ///
        /// @note The pan law at 0x8D480 routes negative gains to these bins.
        constexpr std::uint32_t InvertedBins = 1u << 13 | 1u << 14 | 1u << 15 | 1u << 16 | 1u << 25;
        /// Mask of bins feeding the room effect.
        ///
        /// @note Effect 16 in BLACK's image reads only bin 11.
        constexpr std::uint32_t ReverbBins = 1u << 11;

        /// Gain from the centre channel into each side of the stereo downmix.
        constexpr float CentreFold = 0.707f;
        constexpr float BackFold = 0.707f; ///< Gain from each rear channel into its corresponding stereo side.

        /// Computes distance, crosstalk and I3DL2 direct path attenuation.
        ///
        /// @note DSOUND at 0x21E94D applies pair weights in addition to distance, and the I3DL2 direct level to the
        ///       centre and the crosstalk bins. The HRTF supplies left and right separation.
        /// @param placement Current spatial gains and bearing.
        /// @param bin Destination mix bin.
        /// @return Linear multiplier, unity for nonspatial sources.
        float BinScale(const Placement& placement, std::uint32_t bin) noexcept
        {
            if (!placement.On)
            {
                return 1.0f;
            }
            if (bin == CrosstalkFrontLeft || bin == CrosstalkFrontRight)
            {
                return placement.Attenuation * placement.Front * placement.Direct;
            }
            if (bin == CrosstalkBackLeft || bin == CrosstalkBackRight)
            {
                return placement.Attenuation * placement.Back * placement.Direct;
            }
            if (bin == CentreBin)
            {
                return placement.Attenuation * placement.Direct;
            }
            return placement.Attenuation;
        }

        /// The row of a voice channel's level. A mono 3D voice leaves the HRTF as two ears: the left ear feeds
        /// the left crosstalk bins, the right ear the right ones; the centre hears its direct path, and every
        /// other bin the voice as it is.
        ///
        /// @param placement Current spatial gains and bearing.
        /// @param voice Voice whose channel arrangement determines the gain row.
        /// @param channel Source channel index.
        /// @param bin Destination mix bin.
        /// @return Source row to scale for this route.
        std::uint32_t RowOf(const Placement& placement, const Voice& voice, std::uint32_t channel, std::uint32_t bin) noexcept
        {
            if (!placement.On || voice.Format.Channels != 1)
            {
                return channel;
            }
            if (bin == CrosstalkFrontLeft || bin == CrosstalkBackLeft)
            {
                return LeftEar;
            }
            if (bin == CrosstalkFrontRight || bin == CrosstalkBackRight)
            {
                return RightEar;
            }
            return bin == CentreBin ? DirectRow : DryRow;
        }

        /// Applies the route's polarity and accumulates its level into the speaker row.
        ///
        /// @param bin Destination mix bin.
        /// @param gain Linear amplitude before polarity inversion.
        /// @param row Per-speaker accumulation for one source channel.
        void PlaceBin(std::uint32_t bin, float gain, float* row) noexcept
        {
            const bool inverted = (InvertedBins >> bin & 1) != 0;
            row[BinSpeaker[bin]] += inverted ? -gain : gain;
        }

        /// Saves one mono sample for the far ear's delayed signal.
        ///
        /// @param state Persistent ear history of the current voice.
        /// @param x New sample to append.
        void PushEar(Voice::State& state, float x) noexcept
        {
            state.Ear[state.EarPosition % Voice::State::EarLength] = x;
            state.EarPosition++;
        }

        /// Interpolates a fractional offset into recent mono samples.
        ///
        /// @param state Persistent ear history of the current voice.
        /// @param delay Samples back from the newest entry.
        /// @return Delayed sample, with negative delay treated as zero.
        float EarAt(const Voice::State& state, float delay) noexcept
        {
            const float back = std::max(delay, 0.0f);
            const auto whole = static_cast<std::uint32_t>(back);
            const float part = back - float(whole);
            const float now = state.Ear[(state.EarPosition - 1 - whole) % Voice::State::EarLength];
            const float before = state.Ear[(state.EarPosition - 2 - whole) % Voice::State::EarLength];
            return now + (before - now) * part;
        }
    }

    Mixer::Mixer()
    {
        // Every bin but the last starts a step down.
        binHeadroom.fill(1);
        binHeadroom[MixBinCount - 1] = 0;
    }

    Voice& Mixer::AddVoice(VoiceID id)
    {
        auto& voice = voices[id];
        voice = std::make_unique<Voice>();
        return *voice;
    }

    void Mixer::RemoveVoice(VoiceID id)
    {
        voices.erase(id);
    }

    Voice* Mixer::FindVoice(VoiceID id)
    {
        const auto found = voices.find(id);
        return found == voices.end() ? nullptr : found->second.get();
    }

    void Mixer::StartSynchronized()
    {
        for (auto& [id, voice] : voices)
        {
            voice->Synchronized = false;
        }
    }

    bool Mixer::SetPathLoss(VoiceID id, const PathLoss& loss) noexcept
    {
        Voice* const voice = FindVoice(id);
        if (!voice)
        {
            return false;
        }
        voice->Loss = { std::min(loss.Level, 0), std::min(loss.HFLevel, 0), loss.HFReference };
        return true;
    }

    void Mixer::SetBinHeadroom(std::uint32_t bin, std::uint32_t steps) noexcept
    {
        if (bin < MixBinCount)
        {
            binHeadroom[bin] = static_cast<std::uint8_t>(steps & 7);
        }
    }

    // The gain of each row on each speaker and into the reverb. A hardware voice holds two
    // channels and owns a run of bins, which alternate between them.
    Gains Mixer::LevelsOf(const Voice& voice, const Placement& placement) const
    {
        static constexpr std::uint8_t FrontPair[2] = { 0, 1 };
        const std::uint8_t* const bins = voice.BinCount ? voice.Bins.data() : FrontPair;
        const std::uint32_t count = voice.BinCount ? voice.BinCount : 2;
        const std::uint32_t channels = std::max<std::uint32_t>(voice.Format.Channels, 1);
        const std::uint32_t hardwareVoices = (channels - 1) / 2 + 1;
        const std::uint32_t perVoice = std::max<std::uint32_t>(count / hardwareVoices, 2);
        const std::uint32_t step = channels == 1 ? 1 : 2;
        // Muted speaker bins do not count: such a voice is heard through its effect send.
        bool speakers = false;
        const float loss = GainOf(voice.Loss.Level);
        for (std::uint32_t slot = 0; slot < count; slot++)
        {
            const std::uint32_t bin = bins[slot];
            const std::int8_t speaker = BinSpeaker[bin];
            speakers |= speaker != NoSpeaker && speaker != LowFrequency && voice.BinVolumes[bin] > -10000;
        }
        Gains gains;
        for (std::uint32_t channel = 0; channel < channels && channel < 2; channel++)
        {
            for (std::uint32_t slot = channel; slot < perVoice && slot < count; slot += step)
            {
                const std::uint32_t bin = bins[slot];
                const float gain = GainOf(voice.BinVolumes[bin]) * voice.Volume * voice.Headroom * loss * BinScale(placement, bin);
                const std::uint32_t row = RowOf(placement, voice, channel, bin);
                if (ReverbBins >> bin & 1)
                {
                    gains.Send[row] += std::ldexp(gain, -binHeadroom[bin]);
                    continue;
                }
                if (speakers && BinSpeaker[bin] == NoSpeaker)
                {
                    continue; // Another effect's send.
                }
                float* const out = gains.Out[row];
                if (speakers)
                {
                    PlaceBin(bin, gain, out);
                    continue;
                }
                // A voice with no speaker bin plays on the front pair.
                out[FrontLeft] = std::max(out[FrontLeft], gain);
                out[FrontRight] = std::max(out[FrontRight], gain);
            }
        }
        // A sound placed at NaN goes silent alone; its NaN gain would silence the whole mix.
        for (std::uint32_t row = 0; row < GainRows; row++)
        {
            for (float& out : gains.Out[row])
            {
                if (!std::isfinite(out))
                {
                    out = 0;
                }
            }
            if (!std::isfinite(gains.Send[row]))
            {
                gains.Send[row] = 0;
            }
        }
        return gains;
    }

    // The decoded ADPCM block at title address block. A frame between two blocks reads
    // both, so the one before stays too.
    const std::int16_t* Mixer::DecodedBlock(Voice& voice, std::int64_t block)
    {
        Voice::State& state = voice.Mix;
        if (block == state.Block)
        {
            return state.Decoded[state.Slot];
        }
        const std::int64_t before = state.DecodedThisBlock ? state.Block : -1;
        if (block != state.SpareBlock)
        {
            const std::uint32_t channels = std::min<std::uint32_t>(voice.Format.Channels, 8);
            DecodeADPCMBlock(bjit::guest::ToPointer<const std::uint8_t>(static_cast<bjit::guest::Address>(block)), channels, state.Decoded[state.Slot ^ 1]);
        }
        state.SpareBlock = before;
        state.Block = block;
        state.Slot ^= 1;
        state.DecodedThisBlock = true;
        return state.Decoded[state.Slot];
    }

    float Mixer::Sample(Voice& voice, bjit::guest::Address data, std::uint32_t frame, std::uint32_t channel)
    {
        const SampleFormat& format = voice.Format;
        channel = std::min<std::uint32_t>(channel, format.Channels - 1);
        switch (format.Coding)
        {
        case Encoding::XboxADPCM: {
            const std::int64_t block = std::int64_t(data) + std::int64_t(frame / ADPCMFrames) * ADPCMBlockBytes * format.Channels;
            return float(DecodedBlock(voice, block)[(frame % ADPCMFrames) * format.Channels + channel]) / 32768.0f;
        }
        case Encoding::PCM8:
            return float(bjit::guest::Load<std::uint8_t>(data + frame * format.BlockAlign + channel) - 128) / 128.0f;
        case Encoding::PCM16:
            break;
        }
        return float(bjit::guest::Load<std::int16_t>(data + frame * format.BlockAlign + channel * 2)) / 32768.0f;
    }

    bool Mixer::SetVoiceSource(VoiceSource* expected, VoiceSource* replacement)
    {
        const auto lock = Lock();
        if (source != expected)
            return false;
        source = replacement;
        return true;
    }

    // The stream's two channels at its position, between this frame and the next. Packets
    // finished on the way are played; false once it has run dry.
    bool Mixer::StreamFrame(VoiceID id, Voice& voice, float samples[2], const float* replacement)
    {
        auto frame = static_cast<std::uint32_t>(voice.Position);
        while (!voice.Packets.empty() && frame >= voice.FramesOf(voice.Packets.front().Size))
        {
            voice.Position -= voice.FramesOf(voice.Packets.front().Size);
            voice.Packets.pop_front();
            if (packetListener)
            {
                packetListener->PacketPlayed(id);
            }
            frame = static_cast<std::uint32_t>(voice.Position);
        }
        if (voice.Packets.empty())
        {
            voice.Position = 0;
            if (voice.Ending)
            {
                voice.Deactivate();
            }
            return false;
        }
        const Packet& packet = voice.Packets.front();
        const float t = float(voice.Position - frame);
        const std::uint32_t channels = std::min<std::uint32_t>(voice.Format.Channels, 2);
        if (replacement)
        {
            samples[0] = replacement[0];
            samples[1] = replacement[channels == 2 ? 1 : 0];
            return true;
        }
        for (std::uint32_t channel = 0; channel < channels; channel++)
        {
            const float now = Sample(voice, packet.Data, frame, channel);
            float next = now;
            if (frame + 1 < voice.FramesOf(packet.Size))
            {
                next = Sample(voice, packet.Data, frame + 1, channel);
            }
            else if (voice.Packets.size() > 1)
            {
                next = Sample(voice, voice.Packets[1].Data, 0, channel);
            }
            samples[channel] = now + (next - now) * t;
        }
        if (channels == 1)
        {
            samples[1] = samples[0];
        }
        return true;
    }

    // The buffer's two channels at its position, looping or stopping at the end of its
    // region; false once stopped.
    bool Mixer::BufferFrame(Voice& voice, const Region& region, float samples[2], const float* replacement)
    {
        auto frame = static_cast<std::uint32_t>(voice.Position);
        if (frame >= region.End)
        {
            if (!voice.Looping || region.End <= region.Start)
            {
                voice.Playing = false;
                voice.Position = 0;
                return false;
            }
            voice.Position = region.Start + std::fmod(voice.Position - region.Start, double(region.End - region.Start));
            frame = static_cast<std::uint32_t>(voice.Position);
        }
        if (!voice.Data)
        {
            return false;
        }
        const bjit::guest::Address base = voice.Data + voice.PlayStart;
        // The frame after the last is the loop's start, or the last again.
        std::uint32_t next = frame;
        if (frame + 1 < region.End)
        {
            next = frame + 1;
        }
        else if (voice.Looping)
        {
            next = region.Start;
        }
        const float t = float(voice.Position - frame);
        const std::uint32_t channels = std::min<std::uint32_t>(voice.Format.Channels, 2);
        if (replacement)
        {
            samples[0] = replacement[0];
            samples[1] = replacement[channels == 2 ? 1 : 0];
            return true;
        }
        for (std::uint32_t channel = 0; channel < channels; channel++)
        {
            const float now = Sample(voice, base, frame, channel);
            samples[channel] = now + (Sample(voice, base, next, channel) - now) * t;
        }
        if (channels == 1)
        {
            samples[1] = samples[0];
        }
        return true;
    }

    void Mixer::MixVoice(VoiceID id, Voice& voice, float* out, float* reverbSend, std::uint32_t frames)
    {
        Voice::State& state = voice.Mix;
        const Placement placement = PlaceVoice(voice, listener, surround, headphones);
        const Gains gains = LevelsOf(voice, placement);
        const bool ears = placement.On && voice.Format.Channels == 1;
        const float delay = InterauralDelay(placement.Azimuth, surround);
        // 3D levels follow the listener once a title frame; ramped across the block, so that
        // a fast turn does not click.
        if (!state.HasLevels)
        {
            state.Levels = gains;
            state.Delay = delay;
            state.HasLevels = true;
        }
        const float delayStep = (delay - state.Delay) / float(frames);
        // A level that is zero at both ends of its ramp only ever adds zero: leave it out.
        Lanes lanes;
        for (std::uint32_t row = 0; row < GainRows; row++)
        {
            for (std::uint32_t o = 0; o < SpeakerCount; o++)
            {
                const float from = state.Levels.Out[row][o];
                const float step = (gains.Out[row][o] - from) / float(frames);
                if (from != 0 || step != 0)
                {
                    lanes.Out[lanes.OutCount++] = { row, o, from, step };
                }
            }
            const float from = state.Levels.Send[row];
            const float step = (gains.Send[row] - from) / float(frames);
            if (from != 0 || step != 0)
            {
                lanes.Send[lanes.SendCount++] = { row, 0, from, step };
            }
        }
        Region region{};
        if (!voice.Stream)
        {
            region.Start = voice.Looping ? voice.FramesOf(voice.LoopStart) : 0;
            region.End = voice.FramesOf(voice.Looping ? voice.LoopStart + voice.LoopLength : voice.PlayLength);
        }
        double pitch = double(voice.Frequency ? voice.Frequency : voice.Format.Rate) / MixRate;
        if (placement.Doppler)
        {
            pitch = std::exp2(std::clamp(std::log2(pitch) + placement.Doppler / 4096.0, LowestPitch, HighestPitch));
        }
        // Path loss on every channel; the I3DL2 direct path's filter on a mono 3D voice's ears
        // and centre, at the listener's HF reference.
        state.Loss.Set(voice.Loss.HFLevel, voice.Loss.HFReference, float(MixRate));
        state.Direct.Set(ears ? placement.DirectHF : 0, listener.HFReference, FilterRate);
        // The title may have rewritten sample memory since the last block: a block left
        // behind is decoded again.
        state.SpareBlock = -1;
        state.DecodedThisBlock = false;
        const auto channels = std::min<std::uint32_t>(voice.Format.Channels, 2);
        auto provided = source ? source->RenderVoice(id, voice, pitch, frames) : std::span<const float>();
        for (std::uint32_t i = 0; i < frames; i++)
        {
            float samples[GainRows] = {};
            const float* replacement = channels && provided.size() >= channels ? provided.data() : nullptr;
            if (replacement)
                provided = provided.subspan(channels);
            if (!(voice.Stream ? StreamFrame(id, voice, samples, replacement) : BufferFrame(voice, region, samples, replacement)))
            {
                break;
            }
            // Before the ears, the bins and the reverb send, as the voice processor does.
            voice.Filter.Run(samples, voice.Format.Channels);
            if (state.Loss.IsEnabled())
            {
                for (std::uint32_t channel = 0; channel < channels; channel++)
                {
                    samples[channel] = state.Loss.Run(samples[channel], channel);
                }
            }
            samples[DryRow] = samples[0];
            if (ears)
            {
                const float direct = state.Direct.Run(samples[0], 0);
                samples[DirectRow] = direct;
                state.Delay += delayStep;
                PushEar(state, direct);
                samples[LeftEar] = EarAt(state, state.Delay);
                samples[RightEar] = EarAt(state, -state.Delay);
            }
            float* const frame = out + std::size_t(i) * SpeakerCount;
            for (std::uint32_t k = 0; k < lanes.OutCount; k++)
            {
                Lane& lane = lanes.Out[k];
                lane.Gain += lane.Step;
                frame[lane.Out] += samples[lane.Row] * lane.Gain;
            }
            for (std::uint32_t k = 0; k < lanes.SendCount; k++)
            {
                Lane& lane = lanes.Send[k];
                lane.Gain += lane.Step;
                reverbSend[i] += samples[lane.Row] * lane.Gain;
            }
            voice.Position += pitch;
        }
        state.Levels = gains;
        state.Delay = delay;
    }

    void Mixer::Render(std::span<float> frames, std::uint32_t channels)
    {
        const std::size_t count = frames.size() / channels;
        if (mix.size() < count * SpeakerCount)
        {
            mix.resize(count * SpeakerCount);
            send.resize(count);
        }
        std::fill_n(mix.begin(), count * SpeakerCount, 0.0f);
        std::fill_n(send.begin(), count, 0.0f);
        bool monoOutput = false;
        {
            std::scoped_lock lock(mutex);
            monoOutput = mono;
            for (auto& [id, voice] : voices)
            {
                if (voice->Paused || voice->Synchronized || (!voice->Stream && !voice->Playing))
                {
                    continue;
                }
                MixVoice(id, *voice, mix.data(), send.data(), static_cast<std::uint32_t>(count));
            }
            reverb.Run(std::span(send.data(), count), std::span(mix.data(), count * SpeakerCount));
        }
        // The output clips once, after the speakers are summed.
        for (std::size_t i = 0; i < count; i++)
        {
            const float* const speakers = mix.data() + i * SpeakerCount;
            float* const out = frames.data() + i * channels;
            if (channels >= SpeakerCount)
            {
                for (std::uint32_t c = 0; c < channels; c++)
                {
                    out[c] = c < SpeakerCount ? std::clamp(speakers[c], -1.0f, 1.0f) : 0.0f;
                }
                continue;
            }
            const float left = speakers[FrontLeft] + CentreFold * speakers[Centre] + BackFold * speakers[BackLeft];
            const float right = speakers[FrontRight] + CentreFold * speakers[Centre] + BackFold * speakers[BackRight];
            const float both = 0.5f * (left + right);
            out[0] = std::clamp(monoOutput || channels == 1 ? both : left, -1.0f, 1.0f);
            if (channels > 1)
            {
                out[1] = std::clamp(monoOutput ? both : right, -1.0f, 1.0f);
            }
        }
    }
}
