#include <brunner/render/RendererFactory.hpp>

#include "Log.hpp"
#include "render/null/NullRenderer.hpp"
#include "render/vulkan/VulkanRenderer.hpp"

#include <string>

namespace brunner::render
{
    std::unique_ptr<Renderer> createRenderer(platform::Window* window, bool paced, bool threaded)
    {
        std::string failure;
        if (auto vulkan = VulkanRenderer::create(window, paced, failure))
        {
            logLine("graphics: Vulkan on {}{}", vulkan->capabilities().DeviceName, vulkan->presents() ? "" : ", offscreen");
            return std::make_unique<Renderer>(std::move(vulkan), threaded);
        }
        logLine("graphics: Vulkan is unavailable: {}", failure);
        logLine("graphics: nothing will be drawn");
        return std::make_unique<Renderer>(std::make_unique<NullRenderer>(), threaded);
    }
}
