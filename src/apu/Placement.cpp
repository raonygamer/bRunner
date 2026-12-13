#include <runner/apu/Placement.hpp>

#include <algorithm>
#include <cmath>

namespace runner::apu
{
    namespace
    {
        constexpr std::uint32_t HeadRelative = 1; ///< DS3DMODE for sources already in the listener's frame.
        constexpr std::uint32_t Disabled = 2;     ///< DS3DMODE that bypasses spatial processing.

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
        /// maximum distance, without one the inverse of distance.
        ///
        /// @param voice Source and optional distance curve.
        /// @param distance Separation in title units.
        /// @return Linear gain after applying the distance limits.
        float AttenuationAt(const Voice& voice, float distance) noexcept
        {
            if (distance <= voice.MinDistance)
            {
                return 1.0f;
            }
            const std::vector<float>& curve = voice.RolloffCurve;
            if (curve.empty())
            {
                return voice.MinDistance / std::min(distance, voice.MaxDistance);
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
        float d[3] = { voice.Position3D[0], voice.Position3D[1], voice.Position3D[2] };
        if (!relative)
        {
            for (int i = 0; i < 3; i++)
            {
                d[i] -= listener.Position[i];
            }
        }
        const float distance = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        placement.Attenuation = AttenuationAt(voice, distance);
        static constexpr float HeadFront[3] = { 0, 0, 1 };
        static constexpr float HeadRight[3] = { 1, 0, 0 };
        const float* const top = listener.Top;
        const float* const front = listener.Front;
        const float right[3] = { top[1] * front[2] - top[2] * front[1], top[2] * front[0] - top[0] * front[2], top[0] * front[1] - top[1] * front[0] };
        // The library turns sounds on the horizontal plane only.
        const float level[3] = { d[0], 0, d[2] };
        placement.Azimuth = AzimuthOf(level, relative ? HeadFront : front, relative ? HeadRight : right);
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
