#pragma once

#include <runner/game/Revision.hpp>

#include <bjit/guest/Memory.hpp>

#include <cstddef>
#include <cstdint>

/// DirectSound structures the title shares with its library, as XDK 5849 lays them out.
namespace runner::dsound::layout
{
    using bjit::guest::Address;

    /// Sample encoding and frame geometry shared with XDK 5849.
    ///
    /// @note The formats the title plays use only the PCMWAVEFORMAT prefix of WAVEFORMATEX.
    struct WaveFormat
    {
        static constexpr std::uint16_t PCM = 1;          ///< Format tag for uncompressed samples.
        static constexpr std::uint16_t XboxADPCM = 0x69; ///< Format tag for the console's block codec.

        std::uint16_t FormatTag;             ///< Selects the decoder for this voice.
        std::uint16_t Channels;              ///< Interleaved channels per frame.
        std::uint32_t SamplesPerSecond;      ///< Source rate before pitch and spatial adjustments.
        std::uint32_t AverageBytesPerSecond; ///< Nominal encoded data rate.
        std::uint16_t BlockAlign;            ///< Bytes per whole PCM frame or compressed block.
        std::uint16_t BitsPerSample;         ///< Source precision used to select the PCM decoder.
    };

    /// Creation parameters for a resident or externally supplied sample buffer.
    struct BufferDescription
    {
        std::uint32_t Size;        ///< Length of the guest DSBUFFERDESC in bytes.
        std::uint32_t Flags;       ///< Capabilities requested when the voice is created.
        std::uint32_t BufferBytes; ///< Sample allocation requested in bytes.
        Address Format;            ///< Guest pointer to the source wave format.
        Address MixBins;           ///< Guest pointer to the initial routing list.
        std::uint32_t InputMixBin; ///< Source bin for a mix-in buffer.
    };

    /// Creation parameters for a packet-fed voice.
    struct StreamDescription
    {
        std::uint32_t Flags;              ///< Capabilities requested when the voice is created.
        std::uint32_t MaxAttachedPackets; ///< Maximum submissions outstanding at once.
        Address Format;                   ///< Guest pointer to the source wave format.
        Address Callback;                 ///< Guest completion function, zero for event-based completion.
        Address Context;                  ///< Opaque value returned to the stream callback.
        Address MixBins;                  ///< Guest pointer to the initial routing list.
    };

    /// DSBCAPS and DSSTREAMCAPS flags the replacement reads.
    struct Caps
    {
        static constexpr std::uint32_t Control3D = 0x10; ///< Enables positioning relative to the listener.
        /// 3D, a mix-in or an effect-in buffer: these start without headroom.
        static constexpr std::uint32_t NoDefaultHeadroom = 0x382010;
    };

    /// Guest submission and completion destinations.
    ///
    /// @note The XMEDIAPACKET timestamp lies beyond the fields accessed by the library.
    struct MediaPacket
    {
        static constexpr std::uint32_t StatusSuccess = 0;          ///< Packet consumed to completion.
        static constexpr std::uint32_t StatusPending = 0x8000000A; ///< Submitted packet still owned by the stream.
        static constexpr std::uint32_t StatusFlushed = 0x80004004; ///< Playback aborted before normal completion.

        Address Buffer;        ///< Guest address of the encoded bytes.
        std::uint32_t MaxSize; ///< Number of bytes available to play.
        Address CompletedSize; ///< Optional guest destination for the consumed byte count.
        Address Status;        ///< Optional guest destination for the completion code.
        /// The event to signal, or the context to hand the stream's callback.
        std::uint32_t CompletionEventOrContext;
    };

    /// Input and output requirements reported to a media object client.
    struct MediaInfo
    {
        static constexpr std::uint32_t FixedSampleSize = 0x1;      ///< Input consists of fixed-size samples.
        static constexpr std::uint32_t FixedPacketAlignment = 0x2; ///< Submissions must respect a fixed alignment.

        std::uint32_t Flags;        ///< Sample and packet alignment guarantees.
        std::uint32_t InputSize;    ///< Required input granularity in bytes.
        std::uint32_t OutputSize;   ///< Required output granularity in bytes.
        std::uint32_t MaxLookahead; ///< Input bytes that may be retained before output.
    };

    /// Guest list of destination channels and their gains.
    struct MixBins
    {
        std::uint32_t Count; ///< Number of routing pairs at Pairs.
        Address Pairs;       ///< Guest address of the first MixBinVolumePair.
    };

    /// One destination in an XDK DSMIXBINS array.
    struct MixBinVolumePair
    {
        std::uint32_t MixBin; ///< Index of a speaker or effects bus.
        std::int32_t Volume;  ///< Relative level in hundredths of a decibel.
    };

    /// Filter selection and encoded voice parameters.
    struct FilterDescription
    {
        std::uint32_t Mode;            ///< Low two bits select the filtering mode.
        std::uint32_t QCoefficient;    ///< Resonance parameter in the XDK descriptor.
        std::uint32_t Coefficients[4]; ///< Four packed hardware filter parameters.
    };

    /// Position, direction and falloff for a spatialized buffer.
    struct Buffer3D
    {
        static constexpr std::uint32_t Normal = 0;       ///< DS3DMODE_NORMAL: Position is in the world.
        static constexpr std::uint32_t HeadRelative = 1; ///< DS3DMODE_HEADRELATIVE: Position is from the listener.
        static constexpr std::uint32_t Disabled = 2;     ///< DS3DMODE_DISABLE: the voice is not placed.

        std::uint32_t Size;             ///< Bytes in the guest DS3DBUFFER.
        float Position[3];              ///< Source coordinates in the title's distance units.
        float Velocity[3];              ///< Source motion used to compute Doppler shift.
        std::uint32_t InsideConeAngle;  ///< Angular extent at full level in degrees.
        std::uint32_t OutsideConeAngle; ///< Angle beyond which outside attenuation applies.
        float ConeOrientation[3];       ///< Direction of the sound source's cone.
        std::int32_t ConeOutsideVolume; ///< Outside attenuation in hundredths of a decibel.
        float MinDistance;              ///< Near distance below which the level stops increasing.
        float MaxDistance;              ///< Far distance at which rolloff stops changing.
        std::uint32_t Mode;             ///< Choice of world-relative, head-relative or disabled positioning.
        /// Metres per title unit, times the listener's: the first of the Xbox's own fields, present when Size
        /// covers them. BLACK passes them all (0x8EEAF).
        float DistanceFactor;
        float RolloffFactor; ///< Scale of inverse distance attenuation, times the listener's.
        float DopplerFactor; ///< Scale of the Doppler shift, times the listener's.
    };

    /// The size of a DS3DBUFFER without the Xbox's factors.
    constexpr std::uint32_t Buffer3DBaseSize = 0x40;

    /// A source's I3DL2 settings, DSI3DL2BUFFER, levels in hundredths of a decibel.
    struct I3DL2Source
    {
        std::int32_t Direct;        ///< Direct path level.
        std::int32_t DirectHF;      ///< Direct path level at the listener's HF reference.
        std::int32_t Room;          ///< Room send level.
        std::int32_t RoomHF;        ///< Room send level at the HF reference.
        float RoomRolloff;          ///< How the room send falls with distance.
        std::int32_t ObstructionHF; ///< What something between source and listener takes from the direct path.
        float ObstructionLFRatio;   ///< Share of ObstructionHF that low frequencies lose too.
        std::int32_t OcclusionHF;   ///< What a wall between source and listener takes from both paths.
        float OcclusionLFRatio;     ///< Share of OcclusionHF that low frequencies lose too.
    };

    /// Mixed integer and floating point words describing the room response.
    struct I3DL2Listener
    {
        static constexpr std::uint32_t ValueCount = 12; ///< Number of parameters in DSI3DL2LISTENER.
        /// Bits marking room, room HF, reflections and reverb as integer fields.
        static constexpr std::uint32_t IntegerValues = 1u << 0 | 1u << 1 | 1u << 5 | 1u << 7;
        /// Index of flHFReference, the frequency at which sources' HF levels apply.
        static constexpr std::uint32_t HFReference = 11;

        std::uint32_t Values[ValueCount]; ///< Original words in XDK structure order.
    };

    /// Header followed by one EffectMap per loaded DSP effect.
    struct EffectImageDescription
    {
        std::uint32_t EffectCount;      ///< Number of maps following the header.
        std::uint32_t TotalScratchSize; ///< Combined scratch storage required by the effects.
    };

    /// One effect's memory on the DSP: code, state, Y memory and scratch.
    struct EffectMap
    {
        /// One region of the title-visible effect image.
        struct Segment
        {
            Address Data;       ///< Guest address of the region.
            std::uint32_t Size; ///< Extent of the mapped region in bytes.
        };

        Segment Segments[4]; ///< Code, state, Y memory and scratch in XDK order.
    };

    /// Locates the description in the downloaded DSP image.
    ///
    /// @note XDK 5849 stores two word counts at 0x804 and 0x80C before the variable-length data.
    struct EffectsImage
    {
        static constexpr std::uint32_t SkipCount0 = 0x804;  ///< Offset of the first length in 32-bit words.
        static constexpr std::uint32_t SkipCount1 = 0x80C;  ///< Offset of the second length in 32-bit words.
        static constexpr std::uint32_t Description = 0x818; ///< Base header offset before adding both variable regions.
    };

    /// DSOUTPUTLEVELS: peak meters, 16 dwords.
    constexpr std::uint32_t OutputLevelsSize = 0x40;

    /// Layout of the guest CDirectSoundStream interfaces.
    ///
    /// @note The destructor writes the two vtables at offsets zero and four at 0x218D2B and 0x218D31.
    struct Stream
    {
        /// Original table used by calls through the media object.
        static constexpr game::Address MediaObjectVtable{ 0x002838A0 };
        static constexpr game::Address SecondVtable{ 0x00283890 }; ///< Original table for the secondary interface.
        static constexpr std::uint32_t Size = 0x40;                ///< Bytes reserved for each guest stream object.

        Address Vtable;  ///< Guest pointer for calls on the primary interface.
        Address Vtable2; ///< Guest pointer for calls through the four-byte-adjusted interface.
    };

    static_assert(sizeof(WaveFormat) == 16 && offsetof(WaveFormat, BlockAlign) == 12);
    static_assert(sizeof(BufferDescription) == 24 && offsetof(BufferDescription, MixBins) == 16);
    static_assert(sizeof(StreamDescription) == 24 && offsetof(StreamDescription, MixBins) == 20);
    static_assert(sizeof(MediaPacket) == 20);
    static_assert(sizeof(MediaInfo) == 16);
    static_assert(sizeof(MixBins) == 8 && sizeof(MixBinVolumePair) == 8);
    static_assert(sizeof(FilterDescription) == 24 && offsetof(FilterDescription, Coefficients) == 8);
    static_assert(sizeof(Buffer3D) == 0x4C && offsetof(Buffer3D, MinDistance) == 0x34 && offsetof(Buffer3D, Mode) == 0x3C);
    static_assert(offsetof(Buffer3D, DistanceFactor) == Buffer3DBaseSize);
    static_assert(sizeof(I3DL2Source) == 0x24 && offsetof(I3DL2Source, OcclusionLFRatio) == 0x20);
    static_assert(sizeof(I3DL2Listener) == 48);
    static_assert(sizeof(EffectImageDescription) == 8 && sizeof(EffectMap) == 32);
}
