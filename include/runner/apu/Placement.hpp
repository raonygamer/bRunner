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
    };

    /// Spatial gains and direction for a single voice.
    ///
    /// @note DSOUND at 0x219074 applies distance attenuation and splits power between crosstalk pairs.
    struct Placement
    {
        bool On = false;       ///< Whether the voice participates in spatial processing.
        float Attenuation = 1; ///< Linear distance gain before the front and rear split.
        /// Degrees from straight ahead, positive to the right.
        float Azimuth = 0;
        /// Amplitude share for the front crosstalk pair.
        float Front = 1;
        float Back = 0; ///< Amplitude share for rear speakers, zero in stereo.
    };

    /// Resolves a source relative to the listener and distributes its power.
    ///
    /// @param voice Source with position, rolloff and 3D mode.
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
