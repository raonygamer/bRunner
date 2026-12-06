#include "Check.hpp"

#include "render/null/NullRenderer.hpp"
#include <brunner/nv2a/GPU.hpp>
#include <brunner/render/PassObserver.hpp>
#include <brunner/render/Renderer.hpp>

#include <memory>
#include <string>
#include <vector>

namespace brunner::tests
{
    namespace
    {
        struct Borders final : render::PassObserver
        {
            std::vector<std::string> Events;
            std::vector<render::PassInfo> Passes;

            void frameBegin(render::Backend&, const render::FrameInfo& frame) override
            {
                Events.push_back("frame " + std::to_string(frame.Index));
            }

            void passBegin(render::Backend&, const render::PassInfo& pass) override
            {
                Events.push_back("pass " + std::to_string(pass.Index));
                Passes.push_back(pass);
            }

            void passEnd(render::Backend&, const render::PassInfo& pass) override
            {
                Events.push_back("end " + std::to_string(pass.Index));
            }

            void present(render::Backend&, const render::PresentInfo&) override
            {
                Events.push_back("present");
            }

            void frameEnd(render::Backend&, const render::FrameInfo& frame) override
            {
                Events.push_back("frame end " + std::to_string(frame.Index));
            }
        };

        nv2a::ColorSurface color(bjit::Address address)
        {
            return { { address, 2560, 640, 480 }, nv2a::ColorFormat::X8R8G8B8_Z8R8G8B8 };
        }

        // Records the same frames on the render thread and on the recording one.
        void checkPasses(bool threaded)
        {
            render::Renderer renderer(std::make_unique<render::NullRenderer>(), threaded);
            Borders borders;
            renderer.addObserver(borders);
            nv2a::GPU gpu(renderer);
            const nv2a::ZetaSurface depth{ { 0x80200000, 2560, 640, 480 }, nv2a::ZetaFormat::Z24S8 };
            gpu.setBackBuffer(0x80100000, { 640, 480 });

            gpu.setSurfaces(color(0x80300000), depth);
            gpu.clear({ .Color = true, .Area = { 0, 0, 640, 480 } });
            gpu.clear({ .Depth = true, .Area = { 0, 0, 640, 480 } });
            gpu.setSurfaces(color(0x80100000), depth);
            gpu.clear({ .Color = true, .Area = { 0, 0, 640, 480 } });
            gpu.present(color(0x80100000));
            // Rebinding the same surfaces does not split the next frame's pass.
            gpu.setSurfaces(color(0x80100000), depth);
            gpu.clear({ .Color = true, .Area = { 0, 0, 640, 480 } });
            gpu.setSurfaces(color(0x80100000), depth);
            gpu.clear({ .Color = true, .Area = { 0, 0, 640, 480 } });
            gpu.present(color(0x80100000));

            renderer.finish();
            BRUNNER_CHECK(renderer.frameIndex() == 2);
            BRUNNER_CHECK(renderer.backend().frameIndex() == 2);

            const std::vector<std::string> expected = {
                "frame 0",
                "pass 0",
                "end 0",
                "pass 1",
                "end 1",
                "present",
                "frame end 0",
                "frame 1",
                "pass 0",
                "end 0",
                "present",
                "frame end 1",
            };
            BRUNNER_CHECK(borders.Events == expected);
            BRUNNER_CHECK(borders.Passes.size() == 3);
            if (borders.Passes.size() == 3)
            {
                BRUNNER_CHECK(!borders.Passes[0].BackBuffer);
                BRUNNER_CHECK(borders.Passes[1].BackBuffer);
                BRUNNER_CHECK(borders.Passes[0].Depth == borders.Passes[1].Depth);
                BRUNNER_CHECK(borders.Passes[0].Color != borders.Passes[1].Color);
                BRUNNER_CHECK(borders.Passes[1].Color == borders.Passes[2].Color);
            }
            renderer.removeObserver(borders);
        }

        const TestCase s_Passes("Clears into the same surfaces form one pass, and observers see its borders", []
        {
            checkPasses(false);
        });

        const TestCase s_ThreadedPasses("Frames recorded for the render thread reach the backend and its observers in order", []
        {
            checkPasses(true);
        });
    }
}
