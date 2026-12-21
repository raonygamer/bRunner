#include "Check.hpp"
#include "platform/Lifecycle.hpp"

#include "render/vulkan/VulkanRenderer.hpp"
#include <runner/platform/Window.hpp>
#include <runner/render/PassObserver.hpp>
#include <runner/render/Picture.hpp>
#include <runner/render/Renderer.hpp>
#include <runner/render/vulkan/Pass.hpp>
#include <runner/render/vulkan/Picture.hpp>

#include <chrono>
#include <cstdlib>
#include <memory>
#include <print>
#include <string>
#include <string_view>

namespace runner::tests
{
    namespace
    {
        const TestCase SurfaceReview("Repeated surface advisories preserve a matching swapchain", []
        {
            constexpr auto Identity = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
            const render::vulkan::SwapchainSurface surface{ { 1560, 720 }, { 1280, 720 }, Identity, true };
            RUNNER_CHECK(surface.Matches({ 1280, 720 }, Identity, false));
            RUNNER_CHECK(!surface.Matches({ 1560, 720 }, Identity, false));
            RUNNER_CHECK(!surface.Matches({ 1280, 800 }, Identity, false));
            RUNNER_CHECK(!surface.Matches({ 1280, 720 }, VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR, false));
            RUNNER_CHECK(!surface.Matches({ 1280, 720 }, Identity, true));
        });

        const TestCase Raster("Scene raster matches the fitted picture at the requested height", []
        {
            using render::SceneSample;
            constexpr render::Extent Native{ 640, 480 };
            constexpr render::Extent Full{ 1920, 1080 };
            constexpr render::Extent Quality{ 1280, 720 };
            constexpr render::Extent Classic{ 1440, 1080 };
            RUNNER_CHECK(SceneSample::RasterSize(Native, 1080, Full) == Full);
            RUNNER_CHECK(SceneSample::RasterSize(Native, 720, Full) == Quality);
            RUNNER_CHECK(SceneSample::RasterSize(Native, 1080, Classic) == Classic);
            RUNNER_CHECK(SceneSample::RasterSize(Native, 1080, {}) == Classic);
            RUNNER_CHECK(SceneSample::RasterSize(Native, 0, Full) == Native);
            RUNNER_CHECK(SceneSample::RasterSize({}, 720, Full) == render::Extent{});
        });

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

        const TestCase PictureBlit("Presentation keeps native and generated pictures in the same rectangle", []
        {
            using render::vulkan::CoversOutput;
            using render::vulkan::PictureBlit;
            constexpr render::Extent Source{ 1280, 720 };
            const auto wide = PictureBlit(Source, { 1560, 720 }, 16.f / 9.f);
            RUNNER_CHECK(wide.srcOffsets[1].x == 1280 && wide.srcOffsets[1].y == 720);
            RUNNER_CHECK(wide.dstOffsets[0].x == 140 && wide.dstOffsets[1].x == 1420);
            RUNNER_CHECK(wide.dstOffsets[0].y == 0 && wide.dstOffsets[1].y == 720);
            const auto tall = PictureBlit(Source, { 1280, 961 }, 0);
            RUNNER_CHECK(tall.dstOffsets[0].y == 120 && tall.dstOffsets[1].y == 840);
            const auto anamorphic = PictureBlit({ 640, 480 }, { 1920, 1080 }, 16.f / 9.f);
            RUNNER_CHECK(!CoversOutput(wide, { 1560, 720 }));
            RUNNER_CHECK(!CoversOutput(tall, { 1280, 961 }));
            RUNNER_CHECK(!CoversOutput(PictureBlit(Source, { 1280, 721 }, 0), { 1280, 721 }));
            RUNNER_CHECK(CoversOutput(anamorphic, { 1920, 1080 }));
            RUNNER_CHECK(anamorphic.dstOffsets[0].x == 0 && anamorphic.dstOffsets[1].x == 1920);
            RUNNER_CHECK(anamorphic.dstOffsets[0].y == 0 && anamorphic.dstOffsets[1].y == 1080);
        });

        // Opens a window, so it runs only where asked to, on a display of its own:
        // RUNNER_TEST_WINDOW=1, inside a headless compositor.
        bool IsWindowRequested()
        {
            const char* value = std::getenv("RUNNER_TEST_WINDOW");
            return value && std::string_view(value) == "1";
        }

        /// Rejects the first swapchain request to exercise device fallback on a real window.
        struct Declined final : render::PassObserver, render::vulkan::Presentation
        {
            bool Requested = false;
            bool Opened = false;
            bool Distinct = false;

            unsigned Recordings = 0;
            unsigned Independent = 0;
            bool Valid = true;

            void PassEnd(render::Backend& backend, const render::PassInfo& ended) override
            {
                // Alternate occupied and unused submissions as the slots wrap.
                if (ended.Frame % 3 == 1)
                    return;
                auto pass = render::vulkan::Pass::Open(backend, ended);
                if (!pass)
                {
                    Valid = false;
                    return;
                }
                ++Recordings;
                const auto families = pass->GetQueueFamilies();
                const auto original = pass->Commands;
                Valid &= !pass->BeginAsync(0) && pass->Commands == original;
                const auto commands = pass->BeginAsync(VK_PIPELINE_STAGE_2_TRANSFER_BIT);
                if (commands)
                {
                    ++Independent;
                    const auto next = pass->Commands;
                    Valid &= next && next != original && commands != next && commands != original;
                    Valid &= commands == pass->BeginAsync(VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT) && next == pass->Commands;
                }
                else
                    Valid &= families[0] == families[1] && original == pass->Commands;
            }

            void FrameBegin(render::Backend& backend, const render::FrameInfo& frame) override
            {
                if (frame.Index == 2 && IsAvailable(backend))
                    Requested = Select(backend, *this, this);
            }

            VkSwapchainKHR Open(const VkSwapchainCreateInfoKHR&, const render::vulkan::PresentationQueues& queues, render::vulkan::SwapchainFunctions&) noexcept override
            {
                Opened = true;
                Distinct = queues.Drawing.Handle && queues.Presenting.Handle && queues.Acquisition.Handle && queues.Drawing.Handle != queues.Presenting.Handle && queues.Presenting.Handle != queues.Acquisition.Handle && queues.Drawing.Handle != queues.Acquisition.Handle;
                return VK_NULL_HANDLE;
            }

            void Prepare(VkCommandBuffer, const render::PresentInfo&) noexcept override
            {
            }

            void Drain() noexcept override
            {
            }

            void Close() noexcept override
            {
            }
        };

        // Renders on the GPU, so it runs only where asked to: RUNNER_TEST_GPU=1.
        bool IsGPURequested()
        {
            const char* value = std::getenv("RUNNER_TEST_GPU");
            return value && std::string_view(value) == "1";
        }

        const TestCase Timing("Offscreen frames report the GPU time they take", []
        {
            if (!IsGPURequested())
            {
                std::println("skip: set RUNNER_TEST_GPU=1 to render");
                return;
            }
            std::string failure;
            auto backend = render::VulkanRenderer::Create(nullptr, false, failure);
            if (!backend)
            {
                std::println("skip: no Vulkan device: {}", failure);
                return;
            }
            const auto renderer = std::make_unique<render::Renderer>(std::move(backend));
            const render::Extent size{ 640, 480 };
            const render::TargetHandle target = renderer->CreateTarget({ .Size = size, .PixelFormat = render::Format::BGRA8 });
            RUNNER_CHECK(renderer->GetFrameTime().count() == 0);
            // Slots are measured as they are reused, so more frames than are in flight.
            for (int frame = 0; frame < 8; frame++)
            {
                renderer->BeginPass(target, {}, size, true);
                renderer->Clear({ .Color = true, .ColorValue = { 0.0f, 0.5f, 1.0f, 1.0f }, .Area = { 0, 0, size.Width, size.Height } });
                renderer->Present(target, size, render::Format::BGRA8);
            }
            renderer->Finish();
            if (renderer->GetCapabilities().FrameTiming)
            {
                const auto measured = renderer->GetFrameTime();
                std::println("GPU frame time: {} ns", measured.count());
                RUNNER_CHECK(measured.count() > 0 && measured < std::chrono::milliseconds(100));
            }
            else
            {
                std::println("skip: the device keeps no timestamps");
            }
            renderer->DestroyTarget(target);
        });

        const TestCase Resume("Vulkan resumes on a replacement surface of the same size", []
        {
            if (!IsWindowRequested())
                return;
            auto window = platform::Window::Create("bRunner resume", { 800, 600 });
            RUNNER_CHECK(window);
            if (!window)
                return;
            std::string failure;
            auto backend = render::VulkanRenderer::Create(window.get(), true, failure);
            RUNNER_CHECK(backend && backend->Presents());
            if (!backend)
                return;
            const auto* device = backend.get();
            render::Renderer renderer(std::move(backend));
            const render::Extent size{ 640, 480 };
            const auto target = renderer.CreateTarget({ .Size = size, .PixelFormat = render::Format::BGRA8 });
            const auto draw = [&]
            {
                renderer.BeginPass(target, {}, size, true);
                renderer.Clear({ .Color = true, .ColorValue = { 0.f, 0.5f, 1.f, 1.f }, .Area = { 0, 0, size.Width, size.Height } });
                renderer.Present(target, size, render::Format::BGRA8);
                renderer.Finish();
            };
            draw();
            const auto pixels = window->GetPixelSize();
            for (bool drawWhilePaused : { true, false, true })
            {
                const auto initial = window->GetSurfaceGeneration();
                RUNNER_CHECK(platformevents::SetForeground(false));
                RUNNER_CHECK(!window->HasSurface());
                if (drawWhilePaused)
                {
                    draw();
                    RUNNER_CHECK(!device->Presents());
                }
                RUNNER_CHECK(platformevents::SetForeground(true));
                RUNNER_CHECK(window->HasSurface() && window->GetSurfaceGeneration() != initial);
                RUNNER_CHECK(window->GetPixelSize() == pixels);
                draw();
                RUNNER_CHECK(device->Presents());
            }
            RUNNER_CHECK(device->GetFrameIndex() == 6);
            renderer.DestroyTarget(target);
        });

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
            Declined observer;
            renderer->AddObserver(observer);
            const render::Extent size{ 640, 480 };
            const render::TargetHandle target = renderer->CreateTarget({ .Size = size, .PixelFormat = render::Format::BGRA8 });
            RUNNER_CHECK(target);
            // More frames than are in flight, so that frame slots and swapchain images are
            // reused.
            for (int frame = 0; frame < 8; frame++)
            {
                renderer->BeginPass(target, {}, size, true);
                renderer->Clear({ .Color = true, .ColorValue = { 1.0f, 0.5f, 0.0f, 1.0f }, .Area = { 0, 0, size.Width, size.Height } });
                renderer->Present(target, size, render::Format::BGRA8);
            }
            renderer->Finish();
            RUNNER_CHECK(renderer->GetBackend().GetFrameIndex() == 8);
            renderer->RemoveObserver(observer);
            RUNNER_CHECK(observer.Valid && observer.Recordings >= 5);
            std::println("asynchronous recordings: {} of {}", observer.Independent, observer.Recordings);
            RUNNER_CHECK(observer.Requested == observer.Opened);
            RUNNER_CHECK(!observer.Opened || observer.Distinct);
            std::println("presentation queues: {}", observer.Distinct ? "independent" : "single");
            renderer->DestroyTarget(target);
        });
    }
}
