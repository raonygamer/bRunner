#pragma once

#include <cstdint>

namespace runner
{
    /// How the title's mix, 5.1 as the console's, plays on the host's speakers.
    enum class SpeakerMode : std::uint8_t
    {
        /// In 5.1 where the device has its speakers, otherwise folded to stereo.
        Automatic,
        /// Folded to two speakers.
        Stereo,
        /// In 5.1, which the system folds to the device's speakers where it has fewer.
        Surround,
        /// Folded to two speakers that play the same.
        Mono
    };

    /// How bRunner plays the title's sound, as far as the runtime and mods change it. bRunner's own; modules call
    /// it from any thread.
    class Sound
    {
    public:
        /// Routes the next mix block to the requested speakers.
        ///
        /// @note Only 5.1 pans 3D voices behind the listener. Set the mode before the title first reads the
        ///       console's audio configuration.
        /// @param mode Desired routing or automatic selection by device capability.
        virtual void SetSpeakerMode(SpeakerMode mode) = 0;

    protected:
        /// Leaves output and mixer lifetime to the host.
        ~Sound() = default;
    };
}
