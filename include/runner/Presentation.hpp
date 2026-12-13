#pragma once

#include <runner/nv2a/NativeDraw.hpp>
#include <runner/nv2a/TargetResampling.hpp>
#include <runner/nv2a/TextureMaterial.hpp>

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace runner
{
    // A display the window can show on, as the system reports it.
    struct DisplayInfo
    {
        // Its name, which tells it apart from run to run.
        std::string Name;
        // From 1, in the system's order.
        std::uint32_t Number = 0;
        bool Primary = false;
        // Its desktop's width and height in pixels.
        std::array<std::uint32_t, 2> Desktop{};
        // The sizes it shows fullscreen at, the smallest first.
        std::vector<std::array<std::uint32_t, 2>> Modes;
    };

    enum class WindowMode : std::uint8_t
    {
        // The display switched to the window's size.
        Fullscreen,
        // The window covering the display at its desktop's size.
        Borderless,
        Windowed
    };

    struct WindowPlacement
    {
        // The display's name; the primary display where none has it.
        std::string Display;
        WindowMode Mode = WindowMode::Borderless;
        // Fullscreen, the display's mode, the desktop's where zero; windowed, the window's
        // drawable area, kept as it is where zero. Borderless takes the desktop's.
        std::array<std::uint32_t, 2> Size{};
    };

    // How frames shown as HDR are graded from the title's SDR.
    enum class HDRGrading : std::uint8_t
    {
        // As they are, white at the display's SDR white.
        None,
        // Brighter colours lifted toward the display's peak, white reaching it, keeping
        // their hue.
        ExpandHighlights
    };

    // How bRunner shows the title, as far as the runtime and mods change it: whether the
    // title pauses while its window is in the background, the colours its frames are shown
    // in, the resolution it renders at, how its targets are resampled and its textures'
    // materials, the window's
    // display and mode, the frames' pacing, and the run's end. bRunner's own; modules call it
    // from any thread.
    class Presentation
    {
    public:
        // Whether the title pauses while its window does not have the focus or is
        // minimized: its next frame waits and its sound stops until the window is back.
        virtual void SetPauseUnfocused(bool pausing) noexcept = 0;

        // A matrix, its red, green and blue rows, that each frame's colours are multiplied
        // by as it is shown, from the next frame on; none shows them as the title drew them.
        virtual void SetColourMatrix(std::optional<std::array<float, 9>> matrix) = 0;

        // The frames the title has shown a second, over the last half second.
        virtual float GetFramesPerSecond() const noexcept = 0;

        // Stops the title and ends the run, as closing its window does.
        virtual void RequestExit() noexcept = 0;

        // Ends the run as RequestExit does, then starts bRunner again as it was started, in
        // the process the launcher follows.
        virtual void RequestRestart() noexcept = 0;

        // Renders the title at percent of the window's height, from the next frame on: its
        // surfaces scaled alike, so that what it presents is that high, and kept as the
        // window is resized. 0 renders them at their own size, as bRunner does by default.
        virtual void SetRenderResolution(std::uint32_t percent) noexcept = 0;

        // Whether the title draws its interface now, its HUD, menus and text over the
        // finished scene: what it draws into the back buffer without depth or stencil from
        // then on is drawn at the resolution the picture is shown at, not the scene's, so
        // that it stays sharp however the scene is scaled. On the thread that draws, as it
        // draws: in order with its drawing.
        virtual void SetInterfaceDrawing(bool drawing) = 0;

        // The size of the window's drawable area, in pixels; zero while it is minimized or
        // there is no window.
        virtual std::array<std::uint32_t, 2> GetOutputSize() const noexcept = 0;

        // The size, in pixels, the title's interface is drawn at: the picture's in the
        // window, as frames are fitted to it; zero while there is none.
        virtual std::array<std::uint32_t, 2> GetInterfaceSize() const noexcept = 0;

        // Native drawing: what the runtime draws itself, through bRunner's renderer, in order
        // with the title's drawing, as though the title drew it there: on the surface it
        // draws into, blended as its 2D drawing blends, at the interface's resolution while
        // it draws its interface (nv2a/NativeDraw.hpp). Its images are bRunner's, BGRA8.
        // Each on the thread that draws, as it draws.
        //
        // An image of width by height, its texels undefined until updated: its number, or 0
        // where the title has no device yet.
        virtual std::uint32_t CreateNativeImage(std::uint32_t width, std::uint32_t height) = 0;
        // All of an image's texels, rows rowPitch bytes apart.
        virtual void UpdateNativeImage(std::uint32_t image, std::span<const std::byte> texels, std::uint32_t rowPitch) = 0;
        virtual void DestroyNativeImage(std::uint32_t image) = 0;
        // Triangles, three vertices each, sampling image, cut to clip.
        virtual void DrawNative(std::uint32_t image, std::span<const nv2a::NativeVertex> vertices, nv2a::NativeClip clip) = 0;

        // The displays, as the system last reported them; none without a window.
        virtual std::vector<DisplayInfo> GetDisplays() const = 0;

        // Places the window on a display, fullscreen, borderless or windowed, soon after.
        virtual void PlaceWindow(const WindowPlacement& placement) = 0;

        // Whether frames are shown at the display's vertical blank, from the next frame on:
        // otherwise at once, where the device can.
        virtual void SetVerticalSync(bool on) noexcept = 0;

        // The display's refresh rate, as SetFrameLimit takes it.
        static constexpr std::uint32_t RefreshRateLimit = 1;
        // The most frames a second the title shows, from its next frame on: 0 for no limit,
        // or RefreshRateLimit for the rate of the display the window is on.
        virtual void SetFrameLimit(std::uint32_t framesPerSecond) noexcept = 0;

        // Whether frames can be shown as HDR: the renderer can, and the display the window is
        // on shows HDR.
        virtual bool IsHDRAvailable() const noexcept = 0;

        // Shows frames as HDR, graded so, where it is available, from the next frame on,
        // and again once it is; otherwise as SDR.
        virtual void SetHDROutput(bool on, HDRGrading grading) noexcept = 0;

        // Decides, for each draw that samples a color target the title drew, rendered
        // above the title's resolution, whether each of its taps averages a box of the
        // target, so that passes that shrink or blur it keep what the title's taps would
        // cover; none samples once, as bRunner does by default. From the next draw on; the
        // policy stays loaded while it is set.
        virtual void SetTargetResampling(nv2a::TargetResampling policy) noexcept = 0;

        // Has draws that sample a texture of the title's read it through a material, from
        // the next draw on, its writer kept loaded while the run lasts: its number, for
        // the calls below, or 0 where it has no writer or texels.
        virtual std::uint32_t AttachTextureMaterial(nv2a::TextureMaterial material) = 0;
        virtual void DetachTextureMaterial(std::uint32_t material) = 0;
        virtual void SetTextureMaterialParameters(std::uint32_t material, nv2a::MaterialParameters parameters) = 0;

        // Leaves the frame the title is drawing unshown, the display keeping the one shown
        // before, as while a menu has nothing to draw between two of its pages. Once for each
        // frame; on the thread that draws, as it draws.
        virtual void RepeatFrame() = 0;

    protected:
        ~Presentation() = default;
    };
}
