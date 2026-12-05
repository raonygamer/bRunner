#pragma once

#include <brunner/Export.hpp>

#include <brunner/platform/Window.hpp>
#include <brunner/render/Renderer.hpp>

#include <memory>

namespace brunner::render
{
    // The best renderer the system supports: Vulkan, or else none, which keeps the title
    // running without drawing; OpenGL is to come between them. Renders into window where
    // there is one and the backend can present to it. window must outlive the renderer.
    // Unpaced, presenting does not wait for the display where the backend can avoid it.
    // Threaded, the backend works on a render thread of its own.
    BRUNNER_API std::unique_ptr<Renderer> createRenderer(platform::Window* window, bool paced, bool threaded);
}
