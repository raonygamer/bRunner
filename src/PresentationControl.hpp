#pragma once

#include <runner/Presentation.hpp>
#include <runner/render/Renderer.hpp>

#include <atomic>
#include <mutex>
#include <optional>
#include <thread>

namespace bjit::guest
{
    class Machine;
}

namespace runner
{
    namespace d3d
    {
        class Direct3D;
    }

    namespace nv2a
    {
        class GPU;
    }

    namespace platform
    {
        class AudioOutput;
        class Window;
    }

    // bRunner's Presentation: a thread of its own watches the window and the title's
    // frames. While the window is in the background and the title is to pause, it holds
    // the title at its next frame. Whenever the title shows no frames, held or stalled,
    // as while the compositor holds its presents, the sound stops too: the title's thread
    // feeds the streams the mixer plays, which would run dry and repeat. Made once the
    // parts it uses are, and destroyed before them; window may be null.
    class PresentationControl final : public Presentation
    {
    public:
        // Unlimited, as the command line asks for measuring, frames go without waiting for
        // the display or a limit, whatever the runtime sets.
        PresentationControl(bjit::guest::Machine& guestMachine, platform::Window* hostWindow, render::Renderer& hostRenderer, nv2a::GPU& emulatedGPU, platform::AudioOutput& audioOutput, d3d::Direct3D& d3dReplacement, bool unlimited);
        ~PresentationControl();
        PresentationControl(const PresentationControl&) = delete;
        PresentationControl& operator=(const PresentationControl&) = delete;

        void SetPauseUnfocused(bool pausing) noexcept override;
        void SetColourMatrix(std::optional<std::array<float, 9>> matrix) override;
        float GetFramesPerSecond() const noexcept override;
        void RequestExit() noexcept override;
        void RequestRestart() noexcept override;
        void SetRenderResolution(std::uint32_t percent) noexcept override;
        void SetInterfaceDrawing(bool drawing) override;
        void RepeatFrame() override;
        std::array<std::uint32_t, 2> GetInterfaceSize() const noexcept override;
        std::uint32_t CreateNativeImage(std::uint32_t width, std::uint32_t height) override;
        void UpdateNativeImage(std::uint32_t image, std::span<const std::byte> texels, std::uint32_t rowPitch) override;
        void DestroyNativeImage(std::uint32_t image) override;
        void DrawNative(std::uint32_t image, std::span<const nv2a::NativeVertex> vertices, nv2a::NativeClip clip) override;
        std::array<std::uint32_t, 2> GetOutputSize() const noexcept override;
        std::vector<DisplayInfo> GetDisplays() const override;
        void PlaceWindow(const WindowPlacement& placement) override;
        void SetVerticalSync(bool on) noexcept override;
        void SetFrameLimit(std::uint32_t framesPerSecond) noexcept override;
        bool IsHDRAvailable() const noexcept override;
        void SetHDROutput(bool on, HDRGrading grading) noexcept override;
        void SetTargetResampling(nv2a::TargetResampling policy) noexcept override;
        std::uint32_t AttachTextureMaterial(nv2a::TextureMaterial material) override;
        void DetachTextureMaterial(std::uint32_t material) override;
        void SetTextureMaterialParameters(std::uint32_t material, nv2a::MaterialParameters parameters) override;

        // Lets the title run and the sound play, for good: before the title is stopped.
        void Release() noexcept;

    private:
        void Watch(std::stop_token stop);
        // Hands the GPU the height to render at, from the window's and the percent.
        void ApplyRenderResolution() noexcept;
        // The picture's size in the window, as presentation fits it at the display's aspect;
        // zero without one.
        std::array<std::uint32_t, 2> GetFittedPicture() const noexcept;
        // Hands the title's swaps their limit, the display's rate where it is asked for.
        void ApplyFrameLimit() noexcept;
        // Hands the renderer the HDR output asked for, at the display's luminances, where
        // the display shows HDR.
        void ApplyHDROutput() noexcept;

        bjit::guest::Machine& machine;
        platform::Window* window;
        render::Renderer& renderer;
        nv2a::GPU& gpu;
        platform::AudioOutput& audio;
        d3d::Direct3D& direct3D;
        const bool uncapped;
        std::atomic<bool> pauseUnfocused{ false };
        std::atomic<bool> released{ false };
        std::atomic<float> framesPerSecond{ 0.f };
        // Of the window's height; 0 for the surfaces' own size.
        std::atomic<std::uint32_t> renderPercent{ 0 };
        std::atomic<std::uint32_t> frameLimit{ 0 };
        std::atomic<bool> hdrOn{ false };
        std::atomic<HDRGrading> hdrGrading{ HDRGrading::None };
        // What the renderer was last handed.
        std::optional<render::HDROutput> hdrOutput;
        std::mutex hdrMutex;
        // Last, so that it stops before what it watches goes.
        std::jthread watcher;
    };
}
