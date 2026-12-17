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
    /// A display the window can show on, as the system reports it.
    struct DisplayInfo
    {
        /// Its name, which tells it apart from run to run.
        std::string Name;
        /// From 1, in the system's order.
        std::uint32_t Number = 0;
        bool Primary = false; ///< Whether this display is the default for window placement.
        /// Its desktop's width and height in pixels.
        std::array<std::uint32_t, 2> Desktop{};
        /// The sizes it shows fullscreen at, the smallest first.
        std::vector<std::array<std::uint32_t, 2>> Modes;
    };

    /// How the title's drawable area relates to the desktop.
    enum class WindowMode : std::uint8_t
    {
        /// The display switched to the window's size.
        Fullscreen,
        /// The window covering the display at its desktop's size.
        Borderless,
        Windowed ///< Ordinary window with an independent drawable size.
    };

    /// Requested display, window style and drawable extent.
    struct WindowPlacement
    {
        /// The display's name; the primary display where none has it.
        std::string Display;
        WindowMode Mode = WindowMode::Borderless; ///< Determines whether the display changes resolution.
        /// Fullscreen, the display's mode, the desktop's where zero; windowed, the window's drawable area, kept
        /// as it is where zero. Borderless takes the desktop's.
        std::array<std::uint32_t, 2> Size{};
    };

    /// How frames shown as HDR are graded from the title's SDR.
    enum class HDRGrading : std::uint8_t
    {
        /// As they are, white at the display's SDR white.
        None,
        /// Brighter colours lifted toward the display's peak, white reaching it, keeping their hue.
        ExpandHighlights
    };

    /// How bRunner shows the title, as far as the runtime and mods change it: whether the title pauses while its
    /// window is in the background, the colours its frames are shown in, the resolution it renders at, how its
    /// targets are resampled and its textures' materials, the window's display and mode, the frames' pacing, and
    /// the run's end. bRunner's own; modules call it from any thread.
    class Presentation
    {
    public:
        /// Whether the title pauses while its window does not have the focus or is minimized: its next frame
        /// waits and its sound stops until the window is back.
        ///
        /// @param pausing Whether to pause when minimized or unfocused.
        virtual void SetPauseUnfocused(bool pausing) noexcept = 0;

        /// A matrix, its red, green and blue rows, that each frame's colours are multiplied by as it is shown,
        /// from the next frame on; none shows them as the title drew them.
        ///
        /// @param matrix Row-major RGB transform or no transform for the title's colours.
        virtual void SetColourMatrix(std::optional<std::array<float, 9>> matrix) = 0;

        /// Samples the rate of frames shown by the title.
        ///
        /// @return Frames per second over the last half second.
        virtual float GetFramesPerSecond() const noexcept = 0;

        /// Stops the title and ends the run, as closing its window does.
        virtual void RequestExit() noexcept = 0;

        /// Ends the run as RequestExit does, then starts bRunner again as it was started, in the process the
        /// launcher follows.
        virtual void RequestRestart() noexcept = 0;

        /// Renders the title at percent of the window's height, from the next frame on: its surfaces scaled
        /// alike, so that what it presents is that high, and kept as the window is resized. 0 renders them at
        /// their own size, as bRunner does by default.
        ///
        /// @param percent Percentage of window height or zero for native surfaces.
        virtual void SetRenderResolution(std::uint32_t percent) noexcept = 0;

        /// Whether the title draws its interface now, its HUD, menus and text over the finished scene: what it
        /// draws into the back buffer without depth or stencil from then on is drawn at the resolution the
        /// picture is shown at, not the scene's, so that it stays sharp however the scene is scaled. On the
        /// thread that draws, as it draws: in order with its drawing.
        ///
        /// @param drawing True at the start of the interface pass and false on return to the scene.
        virtual void SetInterfaceDrawing(bool drawing) = 0;

        /// Measures the drawable area in physical pixels.
        ///
        /// @return Width and height, both zero when minimized or running without a window.
        virtual std::array<std::uint32_t, 2> GetOutputSize() const noexcept = 0;

        /// Measures the fitted picture used for interface drawing.
        ///
        /// @return Width and height in pixels or zero when unavailable.
        virtual std::array<std::uint32_t, 2> GetInterfaceSize() const noexcept = 0;

        /// Reserves an uninitialized BGRA8 image for drawing on the title's current target.
        ///
        /// @note Call native drawing operations in draw order on the thread issuing the title's draws. Upload
        ///       texels before first use.
        /// @param width Pixel columns.
        /// @param height Pixel rows.
        /// @return An image handle or zero before the title creates its device.
        virtual std::uint32_t CreateNativeImage(std::uint32_t width, std::uint32_t height) = 0;
        /// Replaces the entire native image in draw order.
        ///
        /// @param image Handle returned by CreateNativeImage.
        /// @param texels BGRA8 rows including any padding.
        /// @param rowPitch Byte distance between successive row starts.
        virtual void UpdateNativeImage(std::uint32_t image, std::span<const std::byte> texels, std::uint32_t rowPitch) = 0;
        /// Retires a native image after its last draw.
        ///
        /// @param image Handle returned by CreateNativeImage.
        virtual void DestroyNativeImage(std::uint32_t image) = 0;
        /// Blends textured triangles into the current target in the title's draw order.
        ///
        /// @param image Native image to sample.
        /// @param vertices Three vertices per triangle.
        /// @param clip Visible rectangle in the drawing coordinate system.
        /// @param depthMode Depth policy for this batch.
        virtual void DrawNative(std::uint32_t image, std::span<const nv2a::NativeVertex> vertices, nv2a::NativeClip clip, nv2a::NativeDepth depthMode = nv2a::NativeDepth::Overlay) = 0;

        /// Reads the system's latest display list.
        ///
        /// @return Available displays or an empty list without a window.
        virtual std::vector<DisplayInfo> GetDisplays() const = 0;

        /// Places the window on a display, fullscreen, borderless or windowed, soon after.
        ///
        /// @param placement Requested monitor, mode and pixel size.
        virtual void PlaceWindow(const WindowPlacement& placement) = 0;

        /// Whether frames are shown at the display's vertical blank, from the next frame on: otherwise at once,
        /// where the device can.
        ///
        /// @param on Whether to wait for vertical blank.
        virtual void SetVerticalSync(bool on) noexcept = 0;

        /// The display's refresh rate, as SetFrameLimit takes it.
        static constexpr std::uint32_t RefreshRateLimit = 1;
        /// The most frames a second the title shows, from its next frame on: 0 for no limit, or RefreshRateLimit
        /// for the rate of the display the window is on.
        ///
        /// @param framesPerSecond Maximum presentation rate, zero for unlimited or RefreshRateLimit to follow the
        ///        display.
        virtual void SetFrameLimit(std::uint32_t framesPerSecond) noexcept = 0;

        /// Checks HDR support along the current output path.
        ///
        /// @return True only if both the renderer and the window's display can show HDR.
        virtual bool IsHDRAvailable() const noexcept = 0;

        /// Shows frames as HDR, graded so, where it is available, from the next frame on, and again once it is;
        /// otherwise as SDR.
        ///
        /// @param on Whether to request HDR where supported.
        /// @param grading Highlight treatment when converting SDR to HDR.
        virtual void SetHDROutput(bool on, HDRGrading grading) noexcept = 0;

        /// Decides, for each draw that samples a color target the title drew, rendered above the title's
        /// resolution, whether each of its taps averages a box of the target, so that passes that shrink or blur
        /// it keep what the title's taps would cover; none samples once, as bRunner does by default. From the
        /// next draw on; the policy stays loaded while it is set.
        ///
        /// @param policy Per-draw decision or null for single samples.
        virtual void SetTargetResampling(nv2a::TargetResampling policy) noexcept = 0;

        /// Installs a material for draws sampling a title texture.
        ///
        /// @note The writer must remain loaded for the rest of the run.
        /// @param material Source texture and shader writer.
        /// @return Material handle or zero if the writer or texels are missing.
        virtual std::uint32_t AttachTextureMaterial(nv2a::TextureMaterial material) = 0;
        /// Restores the texture's normal sampling path.
        ///
        /// @param material Handle returned by AttachTextureMaterial.
        virtual void DetachTextureMaterial(std::uint32_t material) = 0;
        /// Changes the parameters consumed on subsequent draws.
        ///
        /// @param material Handle returned by AttachTextureMaterial.
        /// @param parameters New parameters for the installed writer.
        virtual void SetTextureMaterialParameters(std::uint32_t material, nv2a::MaterialParameters parameters) = 0;

        /// Leaves the frame the title is drawing unshown, the display keeping the one shown before, as while a
        /// menu has nothing to draw between two of its pages. Once for each frame; on the thread that draws, as
        /// it draws.
        virtual void RepeatFrame() = 0;

        /// The most of its time the GPU spends on the title's frames, from its next frame on, as well as
        /// SetFrameLimit's cap: each frame takes at least its GPU time divided by this share, so that the rate
        /// follows what the scene costs. Where the renderer cannot time its frames, frames follow the display's
        /// rate instead, unless SetFrameLimit sets one.
        ///
        /// @param percent Share of the GPU's time, 1 to 100, or zero for no budget.
        virtual void SetFrameBudget(std::uint32_t percent) noexcept = 0;

    protected:
        /// Leaves shutdown of presentation services to the host.
        ~Presentation() = default;
    };
}
