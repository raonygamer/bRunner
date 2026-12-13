#pragma once

#include <runner/Export.hpp>

#include <runner/platform/Window.hpp>
#include <runner/render/Renderer.hpp>

#include <memory>

namespace runner::render
{
    /// Chooses the best available renderer, falling back to a null backend so the title can run without graphics.
    ///
    /// Vulkan can also render offscreen if it cannot present to the window. The OpenGL backend is reserved for a
    /// future fallback between Vulkan and the null backend.
    ///
    /// @param window Destination for presentation, or null for offscreen rendering.
    /// @param paced True to wait for vertical blank, false to present immediately when supported.
    /// @param threaded True to carry out backend work on a dedicated render thread.
    /// @return Renderer owning the selected backend, even if no graphics device is usable.
    /// @note A supplied window must outlive the renderer.
    RUNNER_API std::unique_ptr<Renderer> CreateRenderer(platform::Window* window, bool paced, bool threaded);
}
