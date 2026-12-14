#include "Check.hpp"

#include "render/Picture.hpp"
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
        const TestCase Fit("A fitted picture keeps whole rows and columns at matching display ratios", []
        {
            constexpr float Wide = 16.f / 9.f;
            constexpr render::Extent hd{ 1280, 720 };
            constexpr render::Extent full{ 1920, 1080 };
            RUNNER_CHECK(render::FitPicture(hd, Wide) == hd);
            RUNNER_CHECK(render::FitPicture(full, Wide) == full);
            RUNNER_CHECK(render::FitPicture({ 1280, 960 }, Wide) == hd);
            RUNNER_CHECK(render::FitPicture({ 2560, 1080 }, Wide) == full);
            RUNNER_CHECK(render::FitPicture({}, Wide).Height == 0);
        });

        // Opens a window, so it runs only where asked to, on a display of its own:
        // RUNNER_TEST_WINDOW=1, inside a headless compositor.
        bool IsWindowRequested()
        {
            const char* value = std::getenv("RUNNER_TEST_WINDOW");
            return value && std::string_view(value) == "1";
        }

        const TestCase Present("Frames are presented into a window", []
        {
            if (!IsWindowRequested())
            {
                std::println("skip: set RUNNER_TEST_WINDOW=1 to open a window");
                return;
            }
            auto window = platform::Window::Create("bRunner test", { 800, 600 });
            RUNNER_CHECK(window);
            if (!window)
            {
                return;
            }
            std::string failure;
            auto backend = render::VulkanRenderer::Create(window.get(), true, failure);
            RUNNER_CHECK(backend && backend->Presents());
            if (!backend)
            {
                return;
            }
            const auto renderer = std::make_unique<render::Renderer>(std::move(backend));
            const render::Extent size{ 640, 480 };
            const render::TargetHandle target = renderer->CreateTarget({ .Size = size, .PixelFormat = render::Format::BGRA8 });
            RUNNER_CHECK(target);
            // More frames than are in flight, so that frame slots and swapchain images are
            // reused.
            for (int frame = 0; frame < 8; frame++)
            {
                renderer->BeginPass(target, {}, size, true);
                renderer->Clear({ .Color = true, .ColorValue = { 1.0f, 0.5f, 0.0f, 1.0f }, .Area = { 0, 0, size.Width, size.Height } });
                renderer->Present(target, size);
            }
            renderer->Finish();
            RUNNER_CHECK(renderer->GetBackend().GetFrameIndex() == 8);
            renderer->DestroyTarget(target);
        });
    }
}
