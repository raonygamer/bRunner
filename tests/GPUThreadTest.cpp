#include "Check.hpp"

#include "render/null/NullRenderer.hpp"
#include <runner/nv2a/GPU.hpp>
#include <runner/nv2a/GPUThread.hpp>
#include <runner/render/PassObserver.hpp>
#include <runner/render/Renderer.hpp>

#include <cstdint>
#include <memory>
#include <vector>

namespace runner::tests
{
    namespace
    {
        struct Presents final : render::PassObserver
        {
            std::vector<std::uint64_t> Frames;

            void Present(render::Backend&, const render::PresentInfo& present) override
            {
                Frames.push_back(present.Frame);
            }
        };

        // threads as RUNNER_GPU_THREADS counts them: none, one for the NV2A layer and the
        // renderer, or one each.
        void CheckLayout(std::uint32_t threads)
        {
            render::Renderer renderer(std::make_unique<render::NullRenderer>(), threads == 2);
            Presents presents;
            renderer.AddObserver(presents);
            nv2a::GPU gpu(renderer);
            {
                nv2a::GPUThread thread(gpu, threads >= 1);
                const nv2a::ColorSurface back{ { 0x80100000, 2560, 640, 480 }, nv2a::ColorFormat::X8R8G8B8_Z8R8G8B8 };
                const nv2a::ZetaSurface depth{ { 0x80200000, 2560, 640, 480 }, nv2a::ZetaFormat::Z24S8 };
                thread.SetBackBuffer(back.Memory.Address, { back.Memory.Width, back.Memory.Height });
                thread.SetSurfaces(back, depth);
                for (int frame = 0; frame < 3; frame++)
                {
                    thread.Present(back);
                    thread.Reach(0, static_cast<std::uint32_t>(frame + 1));
                }
                thread.WaitFor(3);
                RUNNER_CHECK(thread.GetReached() == 3);
                // A time never set is reached once the work is done.
                thread.WaitFor(100);
                thread.Finish();
            }
            renderer.Finish();
            RUNNER_CHECK(renderer.GetBackend().GetFrameIndex() == 3);
            RUNNER_CHECK((presents.Frames == std::vector<std::uint64_t>{ 0, 1, 2 }));
            renderer.RemoveObserver(presents);
        }

        const TestCase Layouts("The NV2A layer's work reaches the renderer in order, on and off the title's thread", []
        {
            for (const std::uint32_t threads : { 0u, 1u, 2u })
            {
                CheckLayout(threads);
            }
        });
    }
}
