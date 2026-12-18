#pragma once

#include <runner/Export.hpp>

#include <runner/apu/Voice.hpp>

namespace runner::apu
{
    /// The listener of 3D voices, in the title's world.
    struct Listener3D
    {
        float Position[3] = {};       ///< World coordinates of the listener's head.
        float Front[3] = { 0, 0, 1 }; ///< Forward direction used to resolve source azimuth.
        float Top[3] = { 0, 1, 0 };   ///< Up direction defining the listener's horizontal plane.
        float Velocity[3] = {};       ///< Motion in title units a second, for the Doppler shift.
        float DistanceFactor = 1;     ///< Metres per title unit.
        float RolloffFactor = 1;      ///< Scale of inverse distance attenuation.
        float DopplerFactor = 1;      ///< Scale of the Doppler shift.
        /// The I3DL2 listener's flHFReference: the frequency in hertz at which I3DL2 sources' HF levels apply.
        float HFReference = 5000;
    };

    /// Spatial gains, direction and pitch for a single voice.
    ///
    /// @note DSOUND at 0x219074 works these out from the geometry DSOUND 0x21A553 finds, and DSOUND 0x21E94D,
    ///       0x21EBA1 and 0x21F205 put them in the voice processor's volumes, pitch and filter.
    struct Placement
    {
        bool On = false;       ///< Whether the voice participates in spatial processing.
        float Attenuation = 1; ///< Linear distance gain before the front and rear split.
        /// Degrees from straight ahead, positive to the right.
        float Azimuth = 0;
        /// Amplitude share for the front crosstalk pair.
        float Front = 1;
        float Back = 0; ///< Amplitude share for rear speakers, zero in stereo.
        /// The Doppler shift, in 4096ths of an octave, added to the voice's pitch.
        std::int32_t Doppler = 0;
        /// Linear I3DL2 direct path gain on the centre and the crosstalk bins.
        float Direct = 1;
        /// I3DL2 direct path level at the listener's HF reference, in hundredths of a decibel.
        std::int32_t DirectHF = 0;
    };

    /// Resolves a source relative to the listener and distributes its power.
    ///
    /// @param voice Source with position, motion, rolloff, I3DL2 source and 3D mode.
    /// @param listener World-space reference frame.
    /// @param surround Whether rear speakers are available.
    /// @param headphones Whether to keep the signal in the front pair even on a surround device.
    /// @return Direction and gains, with spatial processing off for nonspatial or disabled voices.
    RUNNER_API Placement PlaceVoice(const Voice& voice, const Listener3D& listener, bool surround, bool headphones) noexcept;

    /// Looks up the delay between ears for a spatial voice.
    ///
    /// @param azimuth Degrees from the front, positive toward the right.
    /// @param surround Mirror rear directions about the speaker plane when using surround.
    /// @return Delay in samples, positive for a later left ear. Invalid table angles yield zero.
    /// @note The far ear's final filter byte at DSOUND 0x2233B0 stores BLACK's light HRTF delay at three-degree
    ///       intervals.
    RUNNER_API float InterauralDelay(float azimuth, bool surround) noexcept;
}
