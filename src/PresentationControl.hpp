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

    /// BRunner's Presentation: a thread of its own watches the window and the title's frames. While the window is
    /// in the background and the title is to pause, it holds the title at its next frame. Whenever the title
    /// shows no frames, held or stalled, as while the compositor holds its presents, the sound stops too: the
    /// title's thread feeds the streams the mixer plays, which would run dry and repeat. Made once the parts it
    /// uses are, and destroyed before them; window may be null.
    class PresentationControl final : public Presentation
    {
    public:
        /// Installs display transforms and starts monitoring presentation.
        ///
        /// @note All borrowed services must outlive the monitoring thread.
        /// @param guestMachine Machine receiving stop and restart requests.
        /// @param hostWindow Window to observe or null for offscreen runs.
        /// @param hostRenderer Backend applying colour grading and synchronization.
        /// @param emulatedGPU Device receiving draw and resolution changes.
        /// @param audioOutput Sound output paused during a stall.
        /// @param d3dReplacement Source of swap counts and frame pacing.
        /// @param unlimited Bypass pacing and synchronization for measurements.
        PresentationControl(bjit::guest::Machine& guestMachine, platform::Window* hostWindow, render::Renderer& hostRenderer, nv2a::GPU& emulatedGPU, platform::AudioOutput& audioOutput, d3d::Direct3D& d3dReplacement, bool unlimited);
        /// Joins the monitor before releasing any pause it imposed.
        ~PresentationControl();
        /// Prevents copying the live service and its registrations.
        PresentationControl(const PresentationControl&) = delete;
        /// Prevents copying the live service and its registrations.
        PresentationControl& operator=(const PresentationControl&) = delete;

        /// @copydoc Presentation::SetPauseUnfocused
        void SetPauseUnfocused(bool pausing) noexcept override;
        /// @copydoc Presentation::SetColourMatrix
        void SetColourMatrix(std::optional<std::array<float, 9>> matrix) override;
        /// @copydoc Presentation::GetFramesPerSecond
        float GetFramesPerSecond() const noexcept override;
        /// @copydoc Presentation::RequestExit
        void RequestExit() noexcept override;
        /// @copydoc Presentation::RequestRestart
        void RequestRestart() noexcept override;
        /// @copydoc Presentation::SetRenderResolution
        void SetRenderResolution(std::uint32_t percent) noexcept override;
        /// @copydoc Presentation::SetInterfaceDrawing
        void SetInterfaceDrawing(bool drawing) override;
        /// @copydoc Presentation::RepeatFrame
        void RepeatFrame() override;
        /// @copydoc Presentation::GetInterfaceSize
        std::array<std::uint32_t, 2> GetInterfaceSize() const noexcept override;
        /// @copydoc Presentation::CreateNativeImage
        std::uint32_t CreateNativeImage(std::uint32_t width, std::uint32_t height) override;
        /// @copydoc Presentation::UpdateNativeImage
        void UpdateNativeImage(std::uint32_t image, std::span<const std::byte> texels, std::uint32_t rowPitch) override;
        /// @copydoc Presentation::DestroyNativeImage
        void DestroyNativeImage(std::uint32_t image) override;
        /// @copydoc Presentation::DrawNative
        void DrawNative(std::uint32_t image, std::span<const nv2a::NativeVertex> vertices, nv2a::NativeClip clip, nv2a::NativeDepth depthMode) override;
        /// @copydoc Presentation::GetOutputSize
        std::array<std::uint32_t, 2> GetOutputSize() const noexcept override;
        /// @copydoc Presentation::GetDisplays
        std::vector<DisplayInfo> GetDisplays() const override;
        /// @copydoc Presentation::PlaceWindow
        void PlaceWindow(const WindowPlacement& placement) override;
        /// @copydoc Presentation::SetVerticalSync
        void SetVerticalSync(bool on) noexcept override;
        /// @copydoc Presentation::SetFrameLimit
        void SetFrameLimit(std::uint32_t framesPerSecond) noexcept override;
        /// @copydoc Presentation::SetFrameBudget
        void SetFrameBudget(std::uint32_t percent) noexcept override;
        /// @copydoc Presentation::IsHDRAvailable
        bool IsHDRAvailable() const noexcept override;
        /// @copydoc Presentation::SetHDROutput
        void SetHDROutput(bool on, HDRGrading grading) noexcept override;
        /// @copydoc Presentation::SetTargetResampling
        void SetTargetResampling(nv2a::TargetResampling policy) noexcept override;
        /// @copydoc Presentation::AttachTextureMaterial
        std::uint32_t AttachTextureMaterial(nv2a::TextureMaterial material) override;
        /// @copydoc Presentation::DetachTextureMaterial
        void DetachTextureMaterial(std::uint32_t material) override;
        /// @copydoc Presentation::SetTextureMaterialParameters
        void SetTextureMaterialParameters(std::uint32_t material, nv2a::MaterialParameters parameters) override;

        /// Lets the title run and the sound play, for good: before the title is stopped.
        void Release() noexcept;

    private:
        /// Tracks focus and presentation progress to coordinate audio, frame rate and title pauses.
        ///
        /// @param stop Shutdown request from the owning thread.
        void Watch(std::stop_token stop);
        /// Hands the GPU the height to render at, from the window's and the percent.
        void ApplyRenderResolution() noexcept;
        /// Measures the aspect-fitted title picture.
        ///
        /// @return Pixel extent or zero without a drawable area.
        std::array<std::uint32_t, 2> GetFittedPicture() const noexcept;
        /// Hands the title's swaps their limit, the display's rate where it is asked for.
        void ApplyFrameLimit() noexcept;
        /// Hands the renderer the HDR output asked for, at the display's luminances, where the display shows HDR.
        void ApplyHDROutput() noexcept;

        bjit::guest::Machine& machine;             ///< Receives requests to terminate the run.
        platform::Window* window;                  ///< Source of focus, output size and display changes, absent offscreen.
        render::Renderer& renderer;                ///< Applies presentation transforms and vertical synchronization.
        nv2a::GPU& gpu;                            ///< Receives native drawing and surface scaling commands.
        platform::AudioOutput& audio;              ///< Suspends playback when the title stops feeding frames.
        d3d::Direct3D& direct3D;                   ///< Provides swap statistics and title pacing.
        const bool uncapped;                       ///< Startup override used for unpaced measurements.
        std::atomic<bool> pauseUnfocused{ false }; ///< Whether loss of focus should suspend the title.
        std::atomic<bool> released{ false };       ///< Prevents the monitor from pausing the title again during shutdown.
        std::atomic<float> framesPerSecond{ 0.f }; ///< Latest completed sample of the swap rate.
        /// Of the window's height; 0 for the surfaces' own size.
        std::atomic<std::uint32_t> renderPercent{ 0 };
        /// Requested frame rate or a sentinel for unlimited or display pacing.
        std::atomic<std::uint32_t> frameLimit{ 0 };
        std::atomic<std::uint32_t> frameBudget{ 0 };            ///< Requested share of the GPU's time in percent, zero for none.
        std::atomic<bool> hdrOn{ false };                       ///< User request retained across display changes.
        std::atomic<HDRGrading> hdrGrading{ HDRGrading::None }; ///< Requested conversion from SDR to HDR.
        /// What the renderer was last handed.
        std::optional<render::HDROutput> hdrOutput;
        std::mutex hdrMutex; ///< Protects the cached HDR output against concurrent changes.
        /// Last, so that it stops before what it watches goes.
        std::jthread watcher;
    };
}
