#pragma once

#include <cstdint>

namespace brunner
{
    // How the title's mix, 5.1 as the console's, plays on the host's speakers.
    enum class SpeakerMode : std::uint8_t
    {
        // In 5.1 where the device has its speakers, otherwise folded to stereo.
        Automatic,
        // Folded to two speakers.
        Stereo,
        // In 5.1, which the system folds to the device's speakers where it has fewer.
        Surround,
        // Folded to two speakers that play the same.
        Mono
    };

    // How bRunner plays the title's sound, as far as the runtime and mods change it.
    // bRunner's own; modules call it from any thread.
    class Sound
    {
    public:
        // Plays the mix as mode says from its next block on. The title's 3D voices pan
        // behind the listener only in 5.1. The console's audio setting reports it to the
        // title, which most read once as they start: set it before then.
        virtual void setSpeakerMode(SpeakerMode mode) = 0;

    protected:
        ~Sound() = default;
    };
}
