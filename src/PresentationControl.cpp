#include "PresentationControl.hpp"
#include <runner/platform/Restart.hpp>
#include <runner/render/Picture.hpp>

#include <runner/Log.hpp>
#include <runner/d3d/Direct3D.hpp>
#include <runner/nv2a/GPU.hpp>
#include <runner/platform/AudioOutput.hpp>
#include <runner/platform/ThreadName.hpp>
#include <runner/platform/Window.hpp>
#include <runner/render/Renderer.hpp>
#include <runner/shader/nv2a/DisplayShaders.hpp>
#include <runner/shader/nv2a/NativeShaders.hpp>
#include <utility>

#include <bjit/guest/Machine.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>

namespace runner
{
    namespace
    {
        /// Monotonic time base for stall detection and frame counting.
        using Clock = std::chrono::steady_clock;

        /// How often the window and the frames are looked at.
        constexpr auto WatchInterval = std::chrono::milliseconds(10);
        /// Longer than this without a frame, the title is stalled: longer than any frame the game takes while it
        /// runs, its loading screens' included.
        constexpr auto Stalled = std::chrono::milliseconds(250);
        /// The span the frame rate is measured over.
        constexpr auto RateSpan = std::chrono::milliseconds(500);
    }

    PresentationControl::PresentationControl(bjit::guest::Machine& guestMachine, platform::Window* hostWindow, render::Renderer& hostRenderer, nv2a::GPU& emulatedGPU, platform::AudioOutput& audioOutput, d3d::Direct3D& d3dReplacement, bool unlimited) :
        machine(guestMachine),
        window(hostWindow),
        renderer(hostRenderer),
        gpu(emulatedGPU),
        audio(audioOutput),
        direct3D(d3dReplacement),
        uncapped(unlimited),
        watcher([this](std::stop_token stop)
    {
        platform::NameThisThread("Presentation");
        Watch(stop);
    })
    {
        // The frames' colours are changed as they are shown, on the renderer's own thread.
        const render::ShaderHandle display = renderer.CreateShader(render::ShaderStage::Vertex, shader::nv2a::WriteDisplayVertexShader());
        renderer.SetColourFilter(display, renderer.CreateShader(render::ShaderStage::Fragment, shader::nv2a::WriteColourMatrixFragmentShader()));
        if (renderer.GetCapabilities().HDROutput)
        {
            renderer.SetHDREncoder(display, renderer.CreateShader(render::ShaderStage::Fragment, shader::nv2a::WriteHDR10FragmentShader()));
        }
        if (machine.GetDebugger())
        {
            const auto vertex = renderer.CreateShader(render::ShaderStage::Vertex, shader::nv2a::WriteNativeVertexShader());
            const auto fragment = renderer.CreateShader(render::ShaderStage::Fragment, shader::nv2a::WriteNativeFragmentShader());
            renderer.SetDirectShaders(vertex, fragment);
        }
    }

    PresentationControl::~PresentationControl()
    {
        watcher.request_stop();
        watcher.join();
        Release();
    }

    void PresentationControl::SetPauseUnfocused(bool pausing) noexcept
    {
        pauseUnfocused = pausing;
    }

    void PresentationControl::SetColourMatrix(std::optional<std::array<float, 9>> matrix)
    {
        renderer.SetColourMatrix(matrix);
    }

    float PresentationControl::GetFramesPerSecond() const noexcept
    {
        return framesPerSecond.load(std::memory_order_relaxed);
    }

    void PresentationControl::RequestExit() noexcept
    {
        Release();
        machine.RequestStop();
    }

    void PresentationControl::RequestRestart() noexcept
    {
        platform::RequestRestart();
        RequestExit();
    }

    void PresentationControl::SetRenderResolution(std::uint32_t percent) noexcept
    {
        renderPercent.store(percent, std::memory_order_relaxed);
        ApplyRenderResolution();
    }

    void PresentationControl::SetInterfaceDrawing(bool drawing)
    {
        direct3D.SetInterface(drawing);
    }

    void PresentationControl::RepeatFrame()
    {
        direct3D.RepeatFrame();
    }

    std::array<std::uint32_t, 2> PresentationControl::GetInterfaceSize() const noexcept
    {
        return GetFittedPicture();
    }

    std::uint32_t PresentationControl::CreateNativeImage(std::uint32_t width, std::uint32_t height)
    {
        return direct3D.CreateNativeImage({ width, height });
    }

    void PresentationControl::UpdateNativeImage(std::uint32_t image, std::span<const std::byte> texels, std::uint32_t rowPitch)
    {
        direct3D.UpdateNativeImage(image, texels, rowPitch);
    }

    void PresentationControl::DestroyNativeImage(std::uint32_t image)
    {
        direct3D.DestroyNativeImage(image);
    }

    void PresentationControl::DrawNative(std::uint32_t image, std::span<const nv2a::NativeVertex> vertices, nv2a::NativeClip clip, nv2a::NativeDepth depthMode)
    {
        direct3D.DrawNative(image, vertices, clip, depthMode);
    }

    std::array<std::uint32_t, 2> PresentationControl::GetOutputSize() const noexcept
    {
        if (!window)
        {
            return {};
        }
        const platform::PixelSize size = window->GetPixelSize();
        return { size.Width, size.Height };
    }

    std::vector<DisplayInfo> PresentationControl::GetDisplays() const
    {
        std::vector<DisplayInfo> result;
        if (!window)
        {
            return result;
        }
        for (const platform::DisplayInfo& display : window->GetDisplays())
        {
            DisplayInfo info{ display.Name, display.Number, display.Primary, { display.Desktop.Width, display.Desktop.Height }, {} };
            for (const platform::PixelSize mode : display.Modes)
            {
                info.Modes.push_back({ mode.Width, mode.Height });
            }
            result.push_back(std::move(info));
        }
        return result;
    }

    void PresentationControl::PlaceWindow(const WindowPlacement& placement)
    {
        if (!window)
        {
            return;
        }
        static_assert(static_cast<int>(WindowMode::Windowed) == static_cast<int>(platform::WindowMode::Windowed));
        window->Place({ placement.Display, static_cast<platform::WindowMode>(placement.Mode), { placement.Size[0], placement.Size[1] } });
    }

    void PresentationControl::SetVerticalSync(bool on) noexcept
    {
        renderer.SetVerticalSync(on && !uncapped);
    }

    void PresentationControl::SetFrameLimit(std::uint32_t limit) noexcept
    {
        frameLimit.store(limit, std::memory_order_relaxed);
        ApplyFrameLimit();
    }

    void PresentationControl::SetFrameBudget(std::uint32_t percent) noexcept
    {
        frameBudget.store(percent, std::memory_order_relaxed);
        ApplyFrameLimit();
    }

    void PresentationControl::ApplyFrameLimit() noexcept
    {
        std::uint32_t limit = uncapped ? 0 : frameLimit.load(std::memory_order_relaxed);
        std::uint32_t budget = uncapped ? 0 : frameBudget.load(std::memory_order_relaxed);
        // Untimed frames follow the display instead, unless a rate is set.
        if (budget && !renderer.GetCapabilities().FrameTiming)
        {
            budget = 0;
            limit = limit ? limit : RefreshRateLimit;
        }
        direct3D.SetFrameBudget(budget);
        if (limit == RefreshRateLimit)
        {
            // None where the rate is unknown, as without a window.
            const float rate = window ? window->GetRefreshRate() : 0.f;
            limit = rate >= 1.f ? static_cast<std::uint32_t>(std::lround(rate)) : 0;
        }
        direct3D.SetFrameLimit(limit);
    }

    bool PresentationControl::IsHDRAvailable() const noexcept
    {
        return renderer.GetCapabilities().HDROutput && window && window->GetHDR().Enabled;
    }

    void PresentationControl::SetHDROutput(bool on, HDRGrading grading) noexcept
    {
        hdrGrading.store(grading, std::memory_order_relaxed);
        hdrOn.store(on, std::memory_order_relaxed);
        ApplyHDROutput();
    }

    void PresentationControl::SetTargetResampling(nv2a::TargetResampling policy) noexcept
    {
        gpu.SetTargetResampling(policy);
    }

    std::uint32_t PresentationControl::AttachTextureMaterial(nv2a::TextureMaterial material)
    {
        return gpu.AttachMaterial(std::move(material));
    }

    void PresentationControl::DetachTextureMaterial(std::uint32_t material)
    {
        gpu.DetachMaterial(material);
    }

    void PresentationControl::SetTextureMaterialParameters(std::uint32_t material, nv2a::MaterialParameters parameters)
    {
        gpu.SetMaterialParameters(material, parameters);
    }

    void PresentationControl::ApplyHDROutput() noexcept
    {
        // Where the system does not say: an SDR white and a peak most HDR displays show.
        constexpr float DefaultPaperWhite = 200.f;
        constexpr float DefaultPeak = 1000.f;
        // Brighter is a display without calibration, reporting PQ's 10000.
        constexpr float MostPeak = 4000.f;
        // The system's SDR white is in units of scRGB's 80 nits.
        constexpr float WhiteUnit = 80.f;
        std::optional<render::HDROutput> output;
        if (hdrOn.load(std::memory_order_relaxed) && IsHDRAvailable())
        {
            const platform::WindowHDR hdr = window->GetHDR();
            render::HDROutput wanted;
            wanted.PaperWhite = hdr.SDRWhite > 1.f ? hdr.SDRWhite * WhiteUnit : DefaultPaperWhite;
            const float peak = wanted.PaperWhite * hdr.Headroom;
            wanted.Peak = hdr.Headroom > 1.f && peak <= MostPeak ? peak : DefaultPeak;
            wanted.ExpandHighlights = hdrGrading.load(std::memory_order_relaxed) == HDRGrading::ExpandHighlights;
            output = wanted;
        }
        const std::lock_guard lock(hdrMutex);
        if (output != hdrOutput)
        {
            hdrOutput = output;
            renderer.SetHDROutput(output);
            if (output)
            {
                LogLine("presentation: HDR, paper white {:.0f} nits, peak {:.0f} nits", output->PaperWhite, output->Peak);
            }
        }
    }

    std::array<std::uint32_t, 2> PresentationControl::GetFittedPicture() const noexcept
    {
        const auto [width, height] = GetOutputSize();
        const auto fit = render::FitPicture({ width, height }, renderer.GetDisplayAspect());
        return { fit.Width, fit.Height };
    }

    void PresentationControl::ApplyRenderResolution() noexcept
    {
        const std::uint32_t percent = renderPercent.load(std::memory_order_relaxed);
        const auto [width, height] = GetOutputSize();
        // The interface at the picture's size in the window, as presentation fits it.
        if (const auto [shownWidth, shownHeight] = GetFittedPicture(); shownWidth != 0 && shownHeight != 0)
        {
            gpu.SetInterfaceSize({ shownWidth, shownHeight });
        }
        if (percent == 0)
        {
            gpu.SetRenderHeight(0);
        }
        else if (height != 0)
        {
            // While minimized, the last height stays.
            gpu.SetRenderHeight(static_cast<std::uint32_t>(std::uint64_t{ height } * percent / 100));
        }
    }

    void PresentationControl::Release() noexcept
    {
        released = true;
        direct3D.Hold(false);
        audio.SetPaused(false);
    }

    void PresentationControl::Watch(std::stop_token stop)
    {
        std::uint64_t lastSwaps = 0;
        Clock::time_point lastFrame = Clock::now();
        std::uint64_t spanSwaps = 0;
        Clock::time_point spanStart = lastFrame;
        bool held = false;
        while (!stop.stop_requested() && !released)
        {
            const Clock::time_point now = Clock::now();
            const std::uint64_t swaps = direct3D.GetSwaps();
            if (swaps != lastSwaps)
            {
                lastSwaps = swaps;
                lastFrame = now;
            }
            if (now - spanStart >= RateSpan)
            {
                const float seconds = std::chrono::duration<float>(now - spanStart).count();
                framesPerSecond.store(static_cast<float>(swaps - spanSwaps) / seconds, std::memory_order_relaxed);
                spanSwaps = swaps;
                spanStart = now;
            }
            const bool hold = pauseUnfocused && window && !window->IsFocused();
            if (hold != held)
            {
                held = hold;
                direct3D.Hold(hold);
                LogLine("presentation: {} while unfocused", hold ? "paused" : "running");
            }
            // The window may have been resized, or moved to another display.
            ApplyRenderResolution();
            ApplyFrameLimit();
            ApplyHDROutput();
            const bool stalled = swaps != 0 && now - lastFrame > Stalled;
            audio.SetPaused(!released && (hold || stalled));
            std::this_thread::sleep_for(WatchInterval);
        }
    }
}
