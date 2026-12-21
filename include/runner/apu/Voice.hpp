#pragma once

#include <runner/apu/VoiceFilter.hpp>

#include <bjit/guest/Memory.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <deque>
#include <vector>

namespace runner::apu
{
    /// The console's audio processor mixes voices into 32 mix bins. Bins 0 to 5 are the speakers in the order
    /// front left, front right, centre, low frequency, back left, back right; the rest feed the DSP's effects.
    constexpr std::uint32_t MixBinCount = 32;
    constexpr std::uint32_t MaxVoiceBins = 8; ///< Maximum number of simultaneous destinations for a voice.
    constexpr std::uint32_t SpeakerCount = 6; ///< Channels in the internal 5.1 mix before downmixing.

    /// Channel indices in one interleaved 5.1 frame.
    enum Speaker : std::uint32_t
    {
        FrontLeft,    ///< Left channel of the front pair.
        FrontRight,   ///< Right channel of the front pair.
        Centre,       ///< Centre channel between the front speakers.
        LowFrequency, ///< Low-frequency effects channel.
        BackLeft,     ///< Left channel behind the listener.
        BackRight     ///< Right channel behind the listener.
    };

    /// Representation of source samples in guest memory.
    enum class Encoding : std::uint8_t
    {
        PCM8,  ///< Unsigned samples centered on 128.
        PCM16, ///< Signed little-endian samples.
        /// Xbox ADPCM: 64 frames in 36 bytes per channel, the IMA code the hardware decodes.
        XboxADPCM
    };

    /// Parameters needed to interpret sample storage and advance the cursor.
    struct SampleFormat
    {
        Encoding Coding = Encoding::PCM16; ///< Determines how the mixer reads each block.
        std::uint16_t Channels = 1;        ///< Number of interleaved channels.
        std::uint32_t Rate = 48000;        ///< Source frames per second before pitch changes.
        /// Guest byte stride of a PCM frame.
        std::uint32_t BlockAlign = 2;
    };

    constexpr std::uint32_t ADPCMFrames = 64;     ///< Playable frames per channel in one compressed block.
    constexpr std::uint32_t ADPCMBlockBytes = 36; ///< Encoded bytes per channel including the predictor header.

    /// Converts a logarithmic level to a linear amplitude.
    ///
    /// @param hundredths Level in hundredths of a decibel.
    /// @return Gain, with silence at or below minus 100 dB.
    inline float GainOf(std::int32_t hundredths) noexcept
    {
        return hundredths <= -10000 ? 0.0f : std::pow(10.0f, float(hundredths) / 2000.0f);
    }

    /// Title memory a stream voice plays, in the order queued.
    struct Packet
    {
        bjit::guest::Address Data = 0; ///< Guest address read as playback progresses.
        std::uint32_t Size = 0;        ///< Encoded bytes remaining available in this submission.
    };

    /// A voice's levels: rows are its channels, or for a mono 3D voice the two ears, the voice itself and its
    /// direct path.
    constexpr std::uint32_t GainRows = 4;
    constexpr std::uint32_t LeftEar = 0;   ///< Gain row for the left channel or left-ear response.
    constexpr std::uint32_t RightEar = 1;  ///< Gain row for the right channel or right-ear response.
    constexpr std::uint32_t DryRow = 2;    ///< Mono sample before the direct path's filter, for the other bins.
    constexpr std::uint32_t DirectRow = 3; ///< Mono sample through the direct path's filter, for the centre.

    /// A 3D voice's DSI3DL2BUFFER: how its environment changes its direct path and its room send, levels in
    /// hundredths of a decibel.
    ///
    /// @note The defaults are the I3DL2 specification's. BLACK sets each 3D voice's at 0x8FDE4 from its voice object,
    ///       which keeps the defaults its voice set-up gives (0x8F03B to 0x8F072): no object reads or writes them
    ///       by property, as their property IDs (0x286FC8 to 0x287048) appear nowhere else in the XBE or on the disc.
    struct I3DL2Source
    {
        std::int32_t Direct = 0;        ///< Direct path level.
        std::int32_t DirectHF = 0;      ///< Direct path level at the listener's HF reference.
        std::int32_t Room = 0;          ///< Room send level.
        std::int32_t RoomHF = 0;        ///< Room send level at the HF reference.
        float RoomRolloff = 0;          ///< How the room send falls with distance.
        std::int32_t ObstructionHF = 0; ///< What something between voice and listener takes from the direct path.
        /// Share of ObstructionHF that low frequencies lose too.
        float ObstructionLFRatio = 0;
        std::int32_t OcclusionHF = 0;   ///< What a wall between voice and listener takes from both paths.
        float OcclusionLFRatio = 0.25f; ///< Share of OcclusionHF that low frequencies lose too.
    };

    /// What a mod takes from a voice on its way to the listener, beyond what the title set: a level, and a level at
    /// a high frequency through a one-pole low pass, applied to all of the voice's output.
    struct PathLoss
    {
        std::int32_t Level = 0;   ///< Gain in hundredths of a decibel, 0 or below.
        std::int32_t HFLevel = 0; ///< Further gain at HFReference, in hundredths of a decibel, 0 or below.
        float HFReference = 5000; ///< Frequency in hertz at which HFLevel applies.
    };

    /// Linear coefficients for mixing one voice into speakers and the room effect.
    struct Gains
    {
        float Out[GainRows][SpeakerCount] = {}; ///< Speaker amplitudes indexed by source row then destination.
        /// Reverb contribution of each source row.
        float Send[GainRows] = {};
    };

    /// One voice of the audio processor: a buffer it plays or loops, or a stream of packets. It reads its samples
    /// from title memory as it plays, as the hardware does.
    struct Voice
    {
        bool Stream = false; ///< Whether the source is a packet queue instead of a resident buffer.
        SampleFormat Format; ///< Source layout shared by the buffer or all queued packets.
        /// The rate it plays at, or 0 for the format's own.
        std::uint32_t Frequency = 0;

        /// Base address of the resident sample allocation.
        bjit::guest::Address Data = 0;
        std::uint32_t Bytes = 0;      ///< Length of resident storage in bytes.
        std::uint32_t PlayStart = 0;  ///< Byte offset into the resident buffer.
        std::uint32_t PlayLength = 0; ///< Number of playable bytes starting at PlayStart.
        std::uint32_t LoopStart = 0;  ///< Byte offset relative to the start of the play region.
        std::uint32_t LoopLength = 0; ///< Length in bytes of the repeated section.
        bool Playing = false;         ///< Whether a resident buffer has an active cursor.
        bool Looping = false;         ///< Whether to wrap at the end of the loop region.

        /// Submissions in play order, with the current packet first.
        std::deque<Packet> Packets;
        bool Active = false; ///< Whether the stream has started accepting data since its last deactivation.
        bool Ending = false; ///< Whether the title requested silence after the last packet.

        bool Paused = false; ///< Whether advancing the cursor is suspended.
        /// Held until the next synchronized start.
        bool Synchronized = false;
        /// Fractional source frame relative to the play region or current packet.
        double Position = 0;

        /// Linear voice gain before routing.
        float Volume = 1;
        float Headroom = 1;                            ///< Linear gain reserved to prevent clipping during summation.
        VoiceFilter Filter;                            ///< Stateful processing applied to each sampled frame.
        std::uint8_t BinCount = 0;                     ///< Number of active entries in Bins.
        std::array<std::uint8_t, MaxVoiceBins> Bins{}; ///< Destination indices for this voice.
        /// Gain in hundredths of a decibel indexed by global bin number.
        std::array<std::int32_t, MixBinCount> BinVolumes{};

        /// Whether the voice was created with spatial control.
        bool Is3D = false;
        /// DS3DMODE: 0 normal, 1 head relative, 2 disabled.
        std::uint32_t Mode3D = 0;
        float Position3D[3] = {}; ///< Source coordinates interpreted according to Mode3D.
        float MinDistance = 1;    ///< Radius of the region with no distance loss.
        float MaxDistance = 1e9f; ///< Distance beyond which attenuation stops changing.
        /// Gain samples evenly spaced between the distance bounds, empty for inverse distance.
        std::vector<float> RolloffCurve;
        float Velocity3D[3] = {}; ///< Source motion in title units a second, for the Doppler shift.
        float DistanceFactor = 1; ///< Metres per title unit, by which the listener's own is multiplied.
        float RolloffFactor = 1;  ///< Scale of inverse distance attenuation, by which the listener's is multiplied.
        float DopplerFactor = 1;  ///< Scale of the Doppler shift, by which the listener's is multiplied.
        I3DL2Source I3DL2;        ///< The environment's effect on the direct path and the room send.
        /// What a mod takes from the voice's output, set through Mixer::SetPathLoss.
        PathLoss Loss;

        /// What the mixer keeps between blocks: the last block's levels, which the next ramps from; a mono 3D
        /// voice's interaural delay and recent samples; decoded ADPCM.
        struct State
        {
            /// Number of recent source frames available to the ear delay.
            static constexpr std::uint32_t EarLength = 64;

            Gains Levels;                  ///< Previous block's endpoint gains for ramping.
            bool HasLevels = false;        ///< Whether a preceding mix block supplied starting levels.
            float Delay = 0;               ///< Last interaural offset in samples.
            float Ear[EarLength] = {};     ///< Circular history of a mono source for delayed ear reads.
            std::uint32_t EarPosition = 0; ///< Cursor in the ear history.
            /// Guest address of the last decoded block or minus one.
            std::int64_t Block = -1;
            std::int64_t SpareBlock = -1;  ///< Other cached guest block in this mix pass or minus one.
            bool DecodedThisBlock = false; ///< Whether the current output block has already used a new decode.
            std::uint8_t Slot = 0;         ///< Index of the current decoded sample array.
            /// Two adjacent blocks of interleaved PCM with space for the predictor.
            std::int16_t Decoded[2][(ADPCMFrames + 1) * 8];
            HFFilter Direct; ///< The I3DL2 direct path's filter of a mono 3D voice.
            HFFilter Loss;   ///< The path loss's filter, on each channel.
        } Mix;               ///< Persistent state owned by the audio thread between render calls.

        /// Counts playable source frames without reading sample memory.
        ///
        /// @param bytes Encoded byte count.
        /// @return Complete frames, excluding a partial PCM frame or ADPCM block.
        std::uint32_t FramesOf(std::uint32_t bytes) const noexcept
        {
            if (Format.Coding == Encoding::XboxADPCM)
            {
                return bytes / (ADPCMBlockBytes * Format.Channels) * ADPCMFrames;
            }
            return bytes / std::max<std::uint32_t>(Format.BlockAlign, 1);
        }

        /// Calculates the encoded extent of a playback position.
        ///
        /// @param frames Number of source frames.
        /// @return Byte count rounded down to whole ADPCM blocks for compressed input.
        std::uint32_t BytesOf(std::uint32_t frames) const noexcept
        {
            if (Format.Coding == Encoding::XboxADPCM)
            {
                return frames / ADPCMFrames * ADPCMBlockBytes * Format.Channels;
            }
            return frames * Format.BlockAlign;
        }

        /// Playback starts over or the samples changed: no filter keeps a tail of what played before.
        void ResetFilters() noexcept
        {
            Filter.Reset();
            Mix.Direct.Reset();
            Mix.Loss.Reset();
        }

        /// Starts a new sound without ramping from the previous sound's placement
        /// or feeding its last samples into the delayed ear.
        void ResetPlayback() noexcept
        {
            ResetFilters();
            Mix.HasLevels = false;
            Mix.EarPosition = 0;
            std::ranges::fill(Mix.Ear, 0.f);
        }

        /// The format or the data changed under the voice: forget what was decoded.
        void ForgetDecoded() noexcept
        {
            Mix.Block = -1;
            Mix.SpareBlock = -1;
        }

        /// A stream goes quiet; once started again it plays unpaused.
        void Deactivate() noexcept
        {
            if (Active)
            {
                Active = false;
                Paused = false;
                Ending = false;
            }
        }
    };
}
