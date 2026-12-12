#include "PresentationControl.hpp"
#include "platform/Restart.hpp"

#include "Log.hpp"
#include <runner/d3d/Direct3D.hpp>
#include <runner/nv2a/GPU.hpp>
#include <runner/platform/AudioOutput.hpp>
#include <runner/platform/ThreadName.hpp>
#include <runner/platform/Window.hpp>
#include <runner/render/Renderer.hpp>
#include <runner/shader/nv2a/DisplayShaders.hpp>
#include <utility>

#include <bjit/guest/Machine.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>

namespace runner
{
    namespace
    {
        using Clock = std::chrono::steady_clock;

        // How often the window and the frames are looked at.
        constexpr auto WatchInterval = std::chrono::milliseconds(10);
        // Longer than this without a frame, the title is stalled: longer than any frame the
        // game takes while it runs, its loading screens' included.
        constexpr auto Stalled = std::chrono::milliseconds(250);
        // The span the frame rate is measured over.
        constexpr auto RateSpan = std::chrono::milliseconds(500);
    }

    PresentationControl::PresentationControl(bjit::guest::Machine& recompiler, platform::Window* window, render::Renderer& renderer, nv2a::GPU& gpu, platform::AudioOutput& audio, d3d::Direct3D& direct3D, bool uncapped) :
        m_Recompiler(recompiler),
        m_Window(window),
        m_Renderer(renderer),
        m_GPU(gpu),
        m_Audio(audio),
        m_Direct3D(direct3D),
        m_Uncapped(uncapped),
        m_Watcher([this](std::stop_token stop)
    {
        platform::nameThisThread("Presentation");
        watch(stop);
    })
    {
        // The frames' colours are changed as they are shown, on the renderer's own thread.
        const render::ShaderHandle display = m_Renderer.createShader(render::ShaderStage::Vertex, shader::nv2a::writeDisplayVertexShader());
        m_Renderer.setColourFilter(display, m_Renderer.createShader(render::ShaderStage::Fragment, shader::nv2a::writeColourMatrixFragmentShader()));
        if (m_Renderer.capabilities().HDROutput)
        {
            m_Renderer.setHDREncoder(display, m_Renderer.createShader(render::ShaderStage::Fragment, shader::nv2a::writeHDR10FragmentShader()));
        }
    }

    PresentationControl::~PresentationControl()
    {
        m_Watcher.request_stop();
        m_Watcher.join();
        release();
    }

    void PresentationControl::setPauseUnfocused(bool pausing) noexcept
    {
        m_PauseUnfocused = pausing;
    }

    void PresentationControl::setColourMatrix(std::optional<std::array<float, 9>> matrix)
    {
        m_Renderer.setColourMatrix(matrix);
    }

    float PresentationControl::framesPerSecond() const noexcept
    {
        return m_FramesPerSecond.load(std::memory_order_relaxed);
    }

    void PresentationControl::requestExit() noexcept
    {
        release();
        m_Recompiler.RequestStop();
    }

    void PresentationControl::requestRestart() noexcept
    {
        platform::requestRestart();
        requestExit();
    }

    void PresentationControl::setRenderResolution(std::uint32_t percent) noexcept
    {
        m_RenderPercent.store(percent, std::memory_order_relaxed);
        applyRenderResolution();
    }

    void PresentationControl::setInterfaceDrawing(bool drawing)
    {
        m_Direct3D.setInterface(drawing);
    }

    void PresentationControl::repeatFrame()
    {
        m_Direct3D.repeatFrame();
    }

    std::array<std::uint32_t, 2> PresentationControl::interfaceSize() const noexcept
    {
        return fittedPicture();
    }

    std::uint32_t PresentationControl::createNativeImage(std::uint32_t width, std::uint32_t height)
    {
        return m_Direct3D.createNativeImage({ width, height });
    }

    void PresentationControl::updateNativeImage(std::uint32_t image, std::span<const std::byte> texels, std::uint32_t rowPitch)
    {
        m_Direct3D.updateNativeImage(image, texels, rowPitch);
    }

    void PresentationControl::destroyNativeImage(std::uint32_t image)
    {
        m_Direct3D.destroyNativeImage(image);
    }

    void PresentationControl::drawNative(std::uint32_t image, std::span<const nv2a::NativeVertex> vertices, nv2a::NativeClip clip)
    {
        m_Direct3D.drawNative(image, vertices, clip);
    }

    std::array<std::uint32_t, 2> PresentationControl::outputSize() const noexcept
    {
        if (!m_Window)
        {
            return {};
        }
        const platform::PixelSize size = m_Window->pixelSize();
        return { size.Width, size.Height };
    }

    std::vector<DisplayInfo> PresentationControl::displays() const
    {
        std::vector<DisplayInfo> result;
        if (!m_Window)
        {
            return result;
        }
        for (const platform::DisplayInfo& display : m_Window->displays())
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

    void PresentationControl::placeWindow(const WindowPlacement& placement)
    {
        if (!m_Window)
        {
            return;
        }
        static_assert(static_cast<int>(WindowMode::Windowed) == static_cast<int>(platform::WindowMode::Windowed));
        m_Window->place({ placement.Display, static_cast<platform::WindowMode>(placement.Mode), { placement.Size[0], placement.Size[1] } });
    }

    void PresentationControl::setVerticalSync(bool on) noexcept
    {
        m_Renderer.setVerticalSync(on && !m_Uncapped);
    }

    void PresentationControl::setFrameLimit(std::uint32_t framesPerSecond) noexcept
    {
        m_FrameLimit.store(framesPerSecond, std::memory_order_relaxed);
        applyFrameLimit();
    }

    void PresentationControl::applyFrameLimit() noexcept
    {
        std::uint32_t limit = m_Uncapped ? 0 : m_FrameLimit.load(std::memory_order_relaxed);
        if (limit == RefreshRateLimit)
        {
            // None where the rate is unknown, as without a window.
            const float rate = m_Window ? m_Window->refreshRate() : 0.f;
            limit = rate >= 1.f ? static_cast<std::uint32_t>(std::lround(rate)) : 0;
        }
        m_Direct3D.setFrameLimit(limit);
    }

    bool PresentationControl::hdrAvailable() const noexcept
    {
        return m_Renderer.capabilities().HDROutput && m_Window && m_Window->hdr().Enabled;
    }

    void PresentationControl::setHDROutput(bool on, HDRGrading grading) noexcept
    {
        m_HDRGrading.store(grading, std::memory_order_relaxed);
        m_HDROn.store(on, std::memory_order_relaxed);
        applyHDROutput();
    }

    void PresentationControl::setTargetResampling(nv2a::TargetResampling policy) noexcept
    {
        m_GPU.setTargetResampling(policy);
    }

    std::uint32_t PresentationControl::attachTextureMaterial(nv2a::TextureMaterial material)
    {
        return m_GPU.attachMaterial(std::move(material));
    }

    void PresentationControl::detachTextureMaterial(std::uint32_t material)
    {
        m_GPU.detachMaterial(material);
    }

    void PresentationControl::setTextureMaterialParameters(std::uint32_t material, nv2a::MaterialParameters parameters)
    {
        m_GPU.setMaterialParameters(material, parameters);
    }

    void PresentationControl::applyHDROutput() noexcept
    {
        // Where the system does not say: an SDR white and a peak most HDR displays show.
        constexpr float DefaultPaperWhite = 200.f;
        constexpr float DefaultPeak = 1000.f;
        // Brighter is a display without calibration, reporting PQ's 10000.
        constexpr float MostPeak = 4000.f;
        // The system's SDR white is in units of scRGB's 80 nits.
        constexpr float WhiteUnit = 80.f;
        std::optional<render::HDROutput> output;
        if (m_HDROn.load(std::memory_order_relaxed) && hdrAvailable())
        {
            const platform::WindowHDR hdr = m_Window->hdr();
            render::HDROutput wanted;
            wanted.PaperWhite = hdr.SDRWhite > 1.f ? hdr.SDRWhite * WhiteUnit : DefaultPaperWhite;
            const float peak = wanted.PaperWhite * hdr.Headroom;
            wanted.Peak = hdr.Headroom > 1.f && peak <= MostPeak ? peak : DefaultPeak;
            wanted.ExpandHighlights = m_HDRGrading.load(std::memory_order_relaxed) == HDRGrading::ExpandHighlights;
            output = wanted;
        }
        const std::lock_guard lock(m_HDRMutex);
        if (output != m_HDROutput)
        {
            m_HDROutput = output;
            m_Renderer.setHDROutput(output);
            if (output)
            {
                logLine("presentation: HDR, paper white {:.0f} nits, peak {:.0f} nits", output->PaperWhite, output->Peak);
            }
        }
    }

    std::array<std::uint32_t, 2> PresentationControl::fittedPicture() const noexcept
    {
        const auto [width, height] = outputSize();
        const float aspect = m_Renderer.displayAspect();
        if (width == 0 || height == 0 || aspect <= 0.f)
        {
            return {};
        }
        const double shown = std::min(static_cast<double>(width), height * static_cast<double>(aspect));
        return { static_cast<std::uint32_t>(shown), static_cast<std::uint32_t>(shown / aspect) };
    }

    void PresentationControl::applyRenderResolution() noexcept
    {
        const std::uint32_t percent = m_RenderPercent.load(std::memory_order_relaxed);
        const auto [width, height] = outputSize();
        // The interface at the picture's size in the window, as presentation fits it.
        if (const auto [shownWidth, shownHeight] = fittedPicture(); shownWidth != 0 && shownHeight != 0)
        {
            m_GPU.setInterfaceSize({ shownWidth, shownHeight });
        }
        if (percent == 0)
        {
            m_GPU.setRenderHeight(0);
        }
        else if (height != 0)
        {
            // While minimized, the last height stays.
            m_GPU.setRenderHeight(static_cast<std::uint32_t>(std::uint64_t{ height } * percent / 100));
        }
    }

    void PresentationControl::release() noexcept
    {
        m_Released = true;
        m_Direct3D.hold(false);
        m_Audio.setPaused(false);
    }

    void PresentationControl::watch(std::stop_token stop)
    {
        std::uint64_t lastSwaps = 0;
        Clock::time_point lastFrame = Clock::now();
        std::uint64_t spanSwaps = 0;
        Clock::time_point spanStart = lastFrame;
        bool held = false;
        while (!stop.stop_requested() && !m_Released)
        {
            const Clock::time_point now = Clock::now();
            const std::uint64_t swaps = m_Direct3D.swaps();
            if (swaps != lastSwaps)
            {
                lastSwaps = swaps;
                lastFrame = now;
            }
            if (now - spanStart >= RateSpan)
            {
                const float seconds = std::chrono::duration<float>(now - spanStart).count();
                m_FramesPerSecond.store(static_cast<float>(swaps - spanSwaps) / seconds, std::memory_order_relaxed);
                spanSwaps = swaps;
                spanStart = now;
            }
            const bool hold = m_PauseUnfocused && m_Window && !m_Window->focused();
            if (hold != held)
            {
                held = hold;
                m_Direct3D.hold(hold);
                logLine("presentation: {} while unfocused", hold ? "paused" : "running");
            }
            // The window may have been resized, or moved to another display.
            applyRenderResolution();
            applyFrameLimit();
            applyHDROutput();
            const bool stalled = swaps != 0 && now - lastFrame > Stalled;
            m_Audio.setPaused(!m_Released && (hold || stalled));
            std::this_thread::sleep_for(WatchInterval);
        }
    }
}
