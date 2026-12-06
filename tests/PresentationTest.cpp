#include "Check.hpp"

#include "render/vulkan/VulkanRenderer.hpp"
#include <runner/platform/Window.hpp>
#include <runner/render/Renderer.hpp>

#include <cstdlib>
#include <memory>
#include <print>
#include <string>
#include <string_view>

namespace runner::tests
{
    namespace
    {
        // Opens a window, so it runs only where asked to, on a display of its own:
        // RUNNER_TEST_WINDOW=1, inside a headless compositor.
        bool windowRequested()
        {
            const char* value = std::getenv("RUNNER_TEST_WINDOW");
            return value && std::string_view(value) == "1";
        }

        const TestCase s_Present("Frames are presented into a window", []
        {
            if (!windowRequested())
            {
                std::println("skip: set RUNNER_TEST_WINDOW=1 to open a window");
                return;
            }
            auto window = platform::Window::create("bRunner test", { 800, 600 });
            RUNNER_CHECK(window);
            if (!window)
            {
                return;
            }
            std::string failure;
            auto backend = render::VulkanRenderer::create(window.get(), true, failure);
            RUNNER_CHECK(backend && backend->presents());
            if (!backend)
            {
                return;
            }
            const auto renderer = std::make_unique<render::Renderer>(std::move(backend));
            const render::Extent size{ 640, 480 };
            const render::TargetHandle target = renderer->createTarget({ .Size = size, .PixelFormat = render::Format::BGRA8 });
            RUNNER_CHECK(target);
            // More frames than are in flight, so that frame slots and swapchain images are
            // reused.
            for (int frame = 0; frame < 8; frame++)
            {
                renderer->beginPass(target, {}, size, true);
                renderer->clear({ .Color = true, .ColorValue = { 1.0f, 0.5f, 0.0f, 1.0f }, .Area = { 0, 0, size.Width, size.Height } });
                renderer->present(target, size);
            }
            renderer->finish();
            RUNNER_CHECK(renderer->backend().frameIndex() == 8);
            renderer->destroyTarget(target);
        });
    }
}
