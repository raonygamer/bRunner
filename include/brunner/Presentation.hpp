#pragma once

#include <array>
#include <cstdint>
#include <optional>

namespace brunner
{
    // How bRunner shows the title, as far as the runtime and mods change it: whether the
    // title pauses while its window is in the background, the colours its frames are shown
    // in, the resolution it renders at, and the run's end. bRunner's own; modules call it
    // from any thread.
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

        // Renders the title at percent of the window's height, from the next frame on: its
        // surfaces scaled alike, so that what it presents is that high, and kept as the
        // window is resized. 0 renders them at their own size, as bRunner does by default.
        virtual void setRenderResolution(std::uint32_t percent) noexcept = 0;

        // The size of the window's drawable area, in pixels; zero while it is minimized or
        // there is no window.
        virtual std::array<std::uint32_t, 2> outputSize() const noexcept = 0;

    protected:
        ~Presentation() = default;
    };
}
