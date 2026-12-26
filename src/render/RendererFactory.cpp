#include <runner/render/RendererFactory.hpp>

#include "render/null/NullRenderer.hpp"
#include "render/vulkan/VulkanRenderer.hpp"
#include <runner/Log.hpp>

#include <string>

namespace runner::render
{
    std::unique_ptr<Renderer> CreateRenderer(platform::Window* window, bool paced, bool threaded)
    {
        std::string failure;
        if (auto vulkan = VulkanRenderer::Create(window, paced, failure))
        {
            LogLine("graphics: Vulkan, {}{}", vulkan->GetCapabilities().DeviceName, vulkan->Presents() ? "" : ", offscreen");
            auto renderer = std::make_unique<Renderer>(std::move(vulkan), threaded);
            renderer->SetVerticalSync(paced);
            return renderer;
        }
        LogLine("graphics: Vulkan unavailable: {}", failure);
        LogLine("graphics: null renderer");
        auto renderer = std::make_unique<Renderer>(std::make_unique<NullRenderer>(), threaded);
        renderer->SetVerticalSync(paced);
        return renderer;
    }
}
