#include "PresentationControl.hpp"

#include "Log.hpp"
#include <brunner/d3d/Direct3D.hpp>
#include <brunner/nv2a/GPU.hpp>
#include <brunner/platform/AudioOutput.hpp>
#include <brunner/platform/ThreadName.hpp>
#include <brunner/platform/Window.hpp>
#include <brunner/render/Renderer.hpp>
#include <brunner/shader/nv2a/DisplayShaders.hpp>

#include <bjit/Recompiler.hpp>

#include <chrono>

namespace brunner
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

    PresentationControl::PresentationControl(bjit::Recompiler& recompiler, platform::Window* window, render::Renderer& renderer, nv2a::GPU& gpu, platform::AudioOutput& audio, d3d::Direct3D& direct3D) :
        m_Recompiler(recompiler),
        m_Window(window),
        m_Renderer(renderer),
        m_GPU(gpu),
        m_Audio(audio),
        m_Direct3D(direct3D),
        m_Watcher([this](std::stop_token stop)
    {
        platform::nameThisThread("Presentation");
        watch(stop);
    })
    {
        // The frames' colours are changed as they are shown, on the renderer's own thread.
        m_Renderer.setColourFilter(m_Renderer.createShader(render::ShaderStage::Vertex, shader::nv2a::writeDisplayVertexShader()), m_Renderer.createShader(render::ShaderStage::Fragment, shader::nv2a::writeColourMatrixFragmentShader()));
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
        m_Recompiler.requestStop();
    }

    void PresentationControl::setRenderResolution(std::uint32_t percent) noexcept
    {
        m_RenderPercent.store(percent, std::memory_order_relaxed);
        applyRenderResolution();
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

    void PresentationControl::applyRenderResolution() noexcept
    {
        const std::uint32_t percent = m_RenderPercent.load(std::memory_order_relaxed);
        const std::uint32_t height = outputSize()[1];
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
                logLine("presentation: the title {} while its window is in the background", hold ? "pauses" : "runs again");
            }
            // The window may have been resized.
            applyRenderResolution();
            const bool stalled = swaps != 0 && now - lastFrame > Stalled;
            m_Audio.setPaused(!m_Released && (hold || stalled));
            std::this_thread::sleep_for(WatchInterval);
        }
    }
}
