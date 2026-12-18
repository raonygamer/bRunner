#include <runner/apu/Placement.hpp>

#include <algorithm>
#include <cmath>

namespace runner::apu
{
    namespace
    {
        constexpr std::uint32_t HeadRelative = 1; ///< DS3DMODE for sources already in the listener's frame.
        constexpr std::uint32_t Disabled = 2;     ///< DS3DMODE that bypasses spatial processing.
        /// The speed of sound in metres a second of the library's Doppler shift.
        ///
        /// @note DSOUND 0x21BB4E compares with 342 (0x22322C) and scales by its inverse (0x283968).
        constexpr float SpeedOfSound = 342;
        constexpr std::int32_t LowestShift = -32767; ///< Doppler shift of a source leaving at the speed of sound.
        constexpr std::int32_t HighestShift = 4096;  ///< Doppler shift of a source nearing at the speed of sound.

        /// Approximates the horizontal bearing by octant.
        ///
        /// @note DSOUND at 0x21BC01 uses this estimate to select the HRTF entry.
        /// @param d Displacement from the listener.
        /// @param front Forward unit direction.
        /// @param right Right unit direction.
        /// @return Degrees from the front, positive right.
        float AzimuthOf(const float d[3], const float front[3], const float right[3]) noexcept
        {
            const float ahead = d[0] * front[0] + d[1] * front[1] + d[2] * front[2];
            const float side = d[0] * right[0] + d[1] * right[1] + d[2] * right[2];
            const float a = std::fabs(ahead);
            const float s = std::fabs(side);
            float degrees = 0;
            if (a > s)
            {
                degrees = 45 * s / a;
            }
            else if (s > 0)
            {
                degrees = 90 - 45 * a / s;
            }
            if (ahead < 0)
            {
                degrees = 180 - degrees;
            }
            return side < 0 ? -degrees : degrees;
        }

        /// 1 inside the minimum distance; the rolloff curve's points spread evenly from the minimum to the
        /// maximum distance, without one the inverse of distance, scaled by the rolloff factor.
        ///
        /// @note DSOUND 0x21B9AD, with the inverse law of DSOUND 0x21B80F: -20 dB log10(1 + rolloff (d / min - 1)).
        /// @param voice Source and optional distance curve.
        /// @param distance Separation in title units.
        /// @param rolloff The listener's and the voice's rolloff factors multiplied.
        /// @return Linear gain after applying the distance limits.
        float AttenuationAt(const Voice& voice, float distance, float rolloff) noexcept
        {
            if (distance <= voice.MinDistance)
            {
                return 1.0f;
            }
            const std::vector<float>& curve = voice.RolloffCurve;
            if (curve.empty())
            {
                const float excess = (std::min(distance, voice.MaxDistance) / voice.MinDistance - 1) * rolloff;
                return excess > 0 ? 1 / (1 + excess) : 1.0f;
            }
            if (voice.MaxDistance <= voice.MinDistance)
            {
                return 1.0f;
            }
            const float at = (std::min(distance, voice.MaxDistance) - voice.MinDistance) / (voice.MaxDistance - voice.MinDistance) * float(curve.size());
            const std::size_t i = std::min(static_cast<std::size_t>(at), curve.size() - 1);
            const float from = i ? curve[i - 1] : 1.0f;
            return from + (curve[i] - from) * (at - float(i));
        }

        /// The share for the crosstalk pair behind, by power: none to 45 degrees, half at 90, all from 135, drawn
        /// towards half and half within half a unit of the head.
        ///
        /// @param azimuth Source bearing in degrees.
        /// @param distance Distance to the listener.
        /// @return Fraction of power assigned to the rear pair.
        float BackShare(float azimuth, float distance) noexcept
        {
            float back = std::clamp(std::fabs(azimuth) / 90 - 0.5f, 0.0f, 1.0f);
            if (distance < 0.5f)
            {
                back = ((back - 0.5f) * distance + 1) * 0.5f;
            }
            return back;
        }

        /// The pitch shift of a source moving along the line to the listener, as the library's linear Doppler law
        /// gives it.
        ///
        /// @note DSOUND 0x21BB4E: 4096 log2(1 - speed / 342), held at the voice processor's pitch range beyond
        ///       the speed of sound.
        /// @param speed How fast the source leaves the listener, in metres a second; negative when nearing.
        /// @return The shift in 4096ths of an octave.
        std::int32_t DopplerOf(float speed) noexcept
        {
            if (speed == 0)
            {
                return 0;
            }
            if (speed >= SpeedOfSound)
            {
                return LowestShift;
            }
            if (speed <= -SpeedOfSound)
            {
                return HighestShift;
            }
            return static_cast<std::int32_t>(std::lrint(4096 * std::log2(1 - speed / SpeedOfSound)));
        }

        /// Sets the I3DL2 source's direct path: its level, with what obstruction and occlusion take from low
        /// frequencies, and its level at the HF reference, with what they take from high ones.
        ///
        /// @note DSOUND 0x22105A. The room send it also works out reaches mix bin 10, which BLACK's effects image
        ///       does not read (see Mixer's ReverbBins), so it is not reproduced.
        /// @param source The voice's I3DL2 source.
        /// @param placement Where Direct and DirectHF go.
        void PlaceDirect(const I3DL2Source& source, Placement& placement) noexcept
        {
            const float obstruction = float(source.ObstructionHF);
            const float occlusion = float(source.OcclusionHF);
            const float low = obstruction * source.ObstructionLFRatio + occlusion * source.OcclusionLFRatio;
            const float high = obstruction * (1 - source.ObstructionLFRatio) + occlusion * (1 - source.OcclusionLFRatio);
            placement.Direct = std::min(GainOf(source.Direct + static_cast<std::int32_t>(low)), 1.0f);
            placement.DirectHF = std::clamp(source.DirectHF + static_cast<std::int32_t>(high), -10000, 0);
        }
    }

    Placement PlaceVoice(const Voice& voice, const Listener3D& listener, bool surround, bool headphones) noexcept
    {
        Placement placement;
        if (!voice.Is3D || voice.Mode3D == Disabled)
        {
            return placement;
        }
        placement.On = true;
        const bool relative = voice.Mode3D == HeadRelative;
        // The library places sounds on the horizontal plane alone: their distance, bearing and
        // Doppler shift leave height out (DSOUND 0x21BBC7 and 0x21DF1E).
        float d[3] = { voice.Position3D[0], 0, voice.Position3D[2] };
        if (!relative)
        {
            d[0] -= listener.Position[0];
            d[2] -= listener.Position[2];
        }
        const float distance = std::sqrt(d[0] * d[0] + d[2] * d[2]);
        placement.Attenuation = AttenuationAt(voice, distance, listener.RolloffFactor * voice.RolloffFactor);
        static constexpr float HeadFront[3] = { 0, 0, 1 };
        static constexpr float HeadRight[3] = { 1, 0, 0 };
        const float* const top = listener.Top;
        const float* const front = listener.Front;
        const float right[3] = { top[1] * front[2] - top[2] * front[1], top[2] * front[0] - top[0] * front[2], top[0] * front[1] - top[1] * front[0] };
        placement.Azimuth = AzimuthOf(d, relative ? HeadFront : front, relative ? HeadRight : right);
        // The relative velocity along the line from the listener (DSOUND 0x21B962); a head-relative
        // source moves in the listener's frame already.
        if (distance > 0)
        {
            float leaving = 0;
            for (const int axis : { 0, 2 })
            {
                leaving += (voice.Velocity3D[axis] - (relative ? 0 : listener.Velocity[axis])) * d[axis] / distance;
            }
            const float scale = listener.DistanceFactor * voice.DistanceFactor * listener.DopplerFactor * voice.DopplerFactor;
            placement.Doppler = DopplerOf(scale * leaving);
        }
        PlaceDirect(voice.I3DL2, placement);
        // Surround without headphones splits the crosstalk pairs.
        if (surround && !headphones)
        {
            const float back = BackShare(placement.Azimuth, distance);
            placement.Front = std::sqrt(1 - back);
            placement.Back = std::sqrt(back);
        }
        return placement;
    }

    float InterauralDelay(float azimuth, bool surround) noexcept
    {
        static constexpr std::uint8_t Delay[61] = {
            0, 2, 3, 4, 4, 5, 6, 9, 10, 11, 12, 12, 13, 14, 17, 18,
            19, 20, 21, 21, 22, 23, 24, 25, 26, 28, 29, 29, 31, 30, 30, 31,
            30, 28, 27, 28, 27, 25, 24, 23, 22, 21, 20, 19, 18, 17, 16, 15,
            14, 13, 13, 12, 11, 8, 7, 6, 6, 3, 2, 2, 0
        };
        if (surround && std::fabs(azimuth) > 90)
        {
            azimuth = std::copysign(180 - std::fabs(azimuth), azimuth);
        }
        if (!(std::fabs(azimuth) <= 180))
        {
            return 0;
        }
        const int degrees = int(std::fabs(azimuth) + 1.5f) / 3 * 3;
        const float delay = Delay[degrees / 3];
        return azimuth < 0 ? -delay : delay;
    }
}
