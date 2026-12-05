#pragma once

#include <array>
#include <optional>

namespace brunner
{
    // How bRunner shows the title, as far as the runtime and mods change it: whether the
    // title pauses while its window is in the background, the colours its frames are shown
    // in, and the run's end. bRunner's own; modules call it from any thread.
    class Presentation
    {
    public:
        // Whether the title pauses while its window does not have the focus or is
        // minimized: its next frame waits and its sound stops until the window is back.
        virtual void setPauseUnfocused(bool pausing) noexcept = 0;

        // A matrix, its red, green and blue rows, that each frame's colours are multiplied
        // by as it is shown, from the next frame on; none shows them as the title drew them.
        virtual void setColourMatrix(std::optional<std::array<float, 9>> matrix) = 0;

        // The frames the title has shown a second, over the last half second.
        virtual float framesPerSecond() const noexcept = 0;

        // Stops the title and ends the run, as closing its window does.
        virtual void requestExit() noexcept = 0;

    protected:
        ~Presentation() = default;
    };
}
