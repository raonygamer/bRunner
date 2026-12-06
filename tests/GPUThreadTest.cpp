#include "Check.hpp"

#include "render/null/NullRenderer.hpp"
#include <brunner/nv2a/GPU.hpp>
#include <brunner/nv2a/GPUThread.hpp>
#include <brunner/render/PassObserver.hpp>
#include <brunner/render/Renderer.hpp>

#include <cstdint>
#include <memory>
#include <vector>

namespace brunner::tests
{
    namespace
    {
        struct Presents final : render::PassObserver
        {
            std::vector<std::uint64_t> Frames;

            void present(render::Backend&, const render::PresentInfo& present) override
            {
                Frames.push_back(present.Frame);
            }
        };

        // threads as BRUNNER_GPU_THREADS counts them: none, one for the NV2A layer and the
        // renderer, or one each.
        void checkLayout(std::uint32_t threads)
        {
            render::Renderer renderer(std::make_unique<render::NullRenderer>(), threads == 2);
            Presents presents;
            renderer.addObserver(presents);
            nv2a::GPU gpu(renderer);
            {
                nv2a::GPUThread thread(gpu, threads >= 1);
                const nv2a::ColorSurface back{ { 0x80100000, 2560, 640, 480 }, nv2a::ColorFormat::X8R8G8B8_Z8R8G8B8 };
                const nv2a::ZetaSurface depth{ { 0x80200000, 2560, 640, 480 }, nv2a::ZetaFormat::Z24S8 };
                thread.setBackBuffer(back.Memory.Address, { back.Memory.Width, back.Memory.Height });
                thread.setSurfaces(back, depth);
                for (int frame = 0; frame < 3; frame++)
                {
                    thread.present(back);
                    thread.reach(0, static_cast<std::uint32_t>(frame + 1));
                }
                thread.waitFor(3);
                BRUNNER_CHECK(thread.reached() == 3);
                // A time never set is reached once the work is done.
                thread.waitFor(100);
                thread.finish();
            }
            renderer.finish();
            BRUNNER_CHECK(renderer.backend().frameIndex() == 3);
            BRUNNER_CHECK((presents.Frames == std::vector<std::uint64_t>{ 0, 1, 2 }));
            renderer.removeObserver(presents);
        }

        const TestCase s_Layouts("The NV2A layer's work reaches the renderer in order, on and off the title's thread", []
        {
            for (const std::uint32_t threads : { 0u, 1u, 2u })
            {
                checkLayout(threads);
            }
        });
    }
}
