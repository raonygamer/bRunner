#include "Check.hpp"

#include "render/null/NullRenderer.hpp"
#include <runner/nv2a/GPU.hpp>
#include <runner/render/PassObserver.hpp>
#include <runner/render/Renderer.hpp>

#include <memory>
#include <string>
#include <vector>

namespace runner::tests
{
    namespace
    {
        /// Observer allocations share the recorder's identifier space without allocating storage.
        const TestCase ObserverHandles("Observer handles are distinct from recorded resources", []
        {
            render::Renderer renderer(std::make_unique<render::NullRenderer>(), false);
            const auto texture = renderer.ReserveTexture();
            const auto shader = renderer.ReserveShader();
            constexpr std::uint32_t Words[] = { 0x07230203u };
            RUNNER_CHECK(texture && texture != renderer.CreateTexture({ .Size = { 1, 1 } }));
            RUNNER_CHECK(shader && shader != renderer.CreateShader(render::ShaderStage::Vertex, Words));
        });

        /// The same shaders at different attachment densities must produce separate pipelines.
        const TestCase RasterSamples("Raster sample counts participate in pipeline lookup", []
        {
            const render::PipelineDescription regular;
            RUNNER_CHECK(regular.Samples == 1);
            auto multi = regular;
            for (std::uint8_t count : { 2, 4, 8 })
            {
                multi.Samples = count;
                RUNNER_CHECK(multi != regular);
                RUNNER_CHECK(render::HashOf(multi) != render::HashOf(regular));
            }
        });

        /// Consumes the camera update on the recording thread.
        struct Borders final : nv2a::SceneObserver
        {
            std::vector<std::string> Events;
            std::vector<render::PassInfo> Passes;
            std::vector<render::PresentInfo> Pictures;
            bool Replace = false;
            bool Recorded = false;

            void SceneDraw(const nv2a::Kelvin&, const shader::nv2a::FragmentShaderKey&, render::DrawCall&) noexcept override
            {
            }

            std::span<const std::byte> RecordMarker(std::span<const std::byte>) noexcept override
            {
                Recorded = true;
                return {};
            }

            bool ResolveScene(render::Backend&, const render::SceneInfo& scene, const render::PassInfo& target) override
            {
                RUNNER_CHECK(scene.Sample.X == 0.25f && scene.Sample.Y == -0.125f);
                RUNNER_CHECK(scene.Source != target.Color && scene.Frame == target.Frame);
                RUNNER_CHECK(scene.Size.Width == 640 && target.Size.Width == 1280);
                Events.emplace_back("resolve");
                return Replace;
            }

            void MarkedPass(render::Backend&, const render::PassInfo& pass, std::span<const std::byte> data) override
            {
                RUNNER_CHECK(data.size() == 1 && data.front() == std::byte{ 42 });
                Events.push_back("marker " + std::to_string(pass.Index));
            }

            void BeforeInterface(render::Backend&, const render::SceneInfo& scene) override
            {
                Events.push_back("scene " + std::to_string(scene.Frame));
            }

            void FrameBegin(render::Backend&, const render::FrameInfo& frame) override
            {
                Events.push_back("frame " + std::to_string(frame.Index));
            }

            void PassBegin(render::Backend&, const render::PassInfo& pass) override
            {
                Events.push_back("pass " + std::to_string(pass.Index));
                Passes.push_back(pass);
            }

            void PassEnd(render::Backend&, const render::PassInfo& pass) override
            {
                Events.push_back("end " + std::to_string(pass.Index));
            }

            void Present(render::Backend&, const render::PresentInfo& picture) override
            {
                Pictures.push_back(picture);
                Events.push_back("present");
            }

            void FrameEnd(render::Backend&, const render::FrameInfo& frame) override
            {
                Events.push_back("frame end " + std::to_string(frame.Index));
            }
        };

        nv2a::ColorSurface Color(bjit::guest::Address address)
        {
            return { { address, 2560, 640, 480 }, nv2a::ColorFormat::X8R8G8B8_Z8R8G8B8 };
        }

        /// An observer matching an independent image needs the same display transform as the source.
        const TestCase DisplayTransform("Observers receive only the colour operations applied to each frame", []
        {
            struct Output final : render::PassObserver
            {
                std::uint32_t Count = 0;

                void Present(render::Backend&, const render::PresentInfo& picture) override
                {
                    if (Count == 0)
                    {
                        RUNNER_CHECK(picture.ColourRows && picture.GammaRamp);
                        const auto& rows = *picture.ColourRows;
                        RUNNER_CHECK(rows[2] == 1 && rows[5] == 1 && rows[8] == 1 && rows[3] > 0);
                    }
                    else
                    {
                        RUNNER_CHECK(!picture.ColourRows && !picture.GammaRamp);
                    }
                    ++Count;
                }
            } output;
            render::Renderer renderer(std::make_unique<render::NullRenderer>(render::Format::RGBA16), false);
            renderer.AddObserver(output);
            renderer.SetColourFilter(renderer.ReserveShader(), renderer.ReserveShader());
            renderer.SetColourMatrix(std::array<float, 9>{ 0, 0, 1, 0, 1, 0, 1, 0, 0 });
            constexpr render::Extent Size{ 64, 64 };
            const auto source = renderer.CreateTarget({ .Size = Size, .PixelFormat = render::Format::RGBA16 });
            renderer.Present(source, Size, render::Format::RGBA16, true, renderer.ReserveTexture());
            renderer.SetColourMatrix(std::nullopt);
            renderer.Present(renderer.CreateTarget({ .Size = Size }), Size, render::Format::BGRA8);
            renderer.Finish();
            RUNNER_CHECK(output.Count == 2);
            renderer.RemoveObserver(output);
        });

        /// A live precision switch also replaces the gamma output at unchanged resolution.
        const TestCase ColorDepth("Title colour depth changes between frames within device limits", []
        {
            for (auto limit : { render::Format::RGBA16, render::Format::BGRA8 })
            {
                render::Renderer renderer(std::make_unique<render::NullRenderer>(limit), false);
                Borders observer;
                renderer.AddObserver(observer);
                nv2a::GPU gpu(renderer);
                const std::array<std::uint8_t, nv2a::GPU::GammaEntries> ramp{};
                gpu.SetGammaRamp(ramp, ramp, ramp);
                const auto surface = Color(0x80100000);
                for (bool deep : { false, true, true })
                {
                    gpu.SetDeepColor(deep);
                    gpu.Present(surface);
                }
                renderer.Finish();
                const auto& pictures = observer.Pictures;
                RUNNER_CHECK(pictures.size() == 3);
                RUNNER_CHECK(pictures[0].SourceFormat == limit && pictures[1].SourceFormat == render::Format::BGRA8 && pictures[2].SourceFormat == limit);
                RUNNER_CHECK(pictures[0].GammaRamp && pictures[0].GammaRamp == pictures[1].GammaRamp && pictures[1].GammaRamp == pictures[2].GammaRamp);
                RUNNER_CHECK(pictures[0].Source && pictures[1].Source && pictures[2].Source);
                RUNNER_CHECK((pictures[0].Source != pictures[1].Source) == (limit == render::Format::RGBA16));
                RUNNER_CHECK((pictures[1].Source != pictures[2].Source) == (limit == render::Format::RGBA16));
                renderer.RemoveObserver(observer);
            }
        });

        // Records the same frames on the render thread and on the recording one.
        void CheckPasses(bool threaded)
        {
            render::Renderer renderer(std::make_unique<render::NullRenderer>(), threaded);
            Borders borders;
            renderer.AddObserver(borders);
            nv2a::GPU gpu(renderer);
            const nv2a::ZetaSurface depth{ { 0x80200000, 2560, 640, 480 }, nv2a::ZetaFormat::Z24S8 };
            gpu.SetBackBuffer(0x80100000, { 640, 480 });

            gpu.SetSurfaces(Color(0x80300000), depth);
            gpu.Clear({ .Color = true, .Area = { 0, 0, 640, 480 } });
            gpu.Clear({ .Depth = true, .Area = { 0, 0, 640, 480 } });
            gpu.SetSurfaces(Color(0x80100000), depth);
            gpu.Clear({ .Color = true, .Area = { 0, 0, 640, 480 } });
            gpu.SetInterface(true);
            gpu.Clear({ .Color = true, .Area = { 0, 0, 10, 10 } });
            gpu.Clear({ .Color = true, .Area = { 0, 0, 10, 10 } });
            gpu.SetInterface(false);
            std::byte value{ 42 };
            Borders other;
            RUNNER_CHECK(gpu.AttachScene(other, nv2a::GPU::SceneStage::Capture));
            RUNNER_CHECK(!gpu.AttachScene(other));
            RUNNER_CHECK(gpu.AttachScene(borders));
            RUNNER_CHECK(!gpu.AttachScene(borders, nv2a::GPU::SceneStage::Capture));
            const auto* current = renderer.GetCurrentPass();
            RUNNER_CHECK(current && current->Color && current->Depth);
            gpu.MarkPass(borders, { &value, 1 });
            RUNNER_CHECK(borders.Recorded && renderer.GetCurrentPass() == current);
            RUNNER_CHECK(!other.Recorded);
            gpu.DetachScene(borders);
            gpu.MarkPass(other, { &value, 1 });
            RUNNER_CHECK(other.Recorded && renderer.GetCurrentPass() == current);
            RUNNER_CHECK(gpu.AttachScene(borders));
            gpu.DetachScene(other);
            gpu.DetachScene(borders);
            renderer.MarkPass(borders, { &value, 1 });
            RUNNER_CHECK(!renderer.GetCurrentPass());
            // Nothing has drawn since, so a second marker refers to the same pass.
            renderer.MarkPass(borders, { &value, 1 });
            gpu.Present(Color(0x80100000));
            // The next frame has no pass to mark yet.
            renderer.MarkPass(borders, { &value, 1 });
            // Rebinding the same surfaces does not split the next frame's pass.
            gpu.SetSurfaces(Color(0x80100000), depth);
            gpu.Clear({ .Color = true, .Area = { 0, 0, 640, 480 } });
            gpu.SetSurfaces(Color(0x80100000), depth);
            gpu.Clear({ .Color = true, .Area = { 0, 0, 640, 480 } });
            gpu.Present(Color(0x80100000));

            renderer.Finish();
            RUNNER_CHECK(renderer.GetFrameIndex() == 2);
            RUNNER_CHECK(renderer.GetBackend().GetFrameIndex() == 2);

            const std::vector<std::string> expected = {
                "frame 0",
                "pass 0",
                "end 0",
                "pass 1",
                "end 1",
                "scene 0",
                "pass 2",
                "end 2",
                "marker 2",
                "marker 2",
                "present",
                "frame end 0",
                "frame 1",
                "pass 0",
                "end 0",
                "present",
                "frame end 1",
            };
            RUNNER_CHECK(borders.Events == expected);
            RUNNER_CHECK(borders.Passes.size() == 4);
            if (borders.Passes.size() == 4)
            {
                RUNNER_CHECK(!borders.Passes[0].BackBuffer);
                RUNNER_CHECK(borders.Passes[1].BackBuffer);
                RUNNER_CHECK(borders.Passes[0].Depth == borders.Passes[1].Depth);
                RUNNER_CHECK(borders.Passes[0].Color != borders.Passes[1].Color);
                RUNNER_CHECK(borders.Passes[1].Color == borders.Passes[2].Color);
            }
            renderer.RemoveObserver(borders);
        }

        const TestCase Direct("Independent frames preserve an unfinished title pass and release producer storage", []
        {
            render::Renderer renderer(std::make_unique<render::NullRenderer>(), true);
            Borders borders;
            renderer.AddObserver(borders);
            renderer.SetDirectShaders(render::ShaderHandle{ 1 }, render::ShaderHandle{ 2 });
            const auto target = renderer.CreateTarget({ .Size = { 64, 64 }, .PixelFormat = render::Format::BGRA8 });
            renderer.BeginPass(target, {}, { 64, 64 }, true);
            renderer.Finish();

            auto image = std::make_shared<render::DirectImage>();
            image->Size = { 1, 1 };
            auto frame = std::make_shared<render::DirectFrame>();
            frame->Size = { 128, 128 };
            frame->Image = image;
            frame->Batches.push_back({ { 0, 0, 128, 128 }, 0, 3 });
            RUNNER_CHECK(!renderer.SubmitDirect(frame));
            image->Texels.resize(4);
            RUNNER_CHECK(!renderer.SubmitDirect(frame));
            frame->Vertices.resize(3);
            const std::weak_ptr atlas = image;
            image.reset();
            for (int i = 0; i < 2; ++i)
            {
                RUNNER_CHECK(renderer.SubmitDirect(frame));
                renderer.Finish();
            }
            RUNNER_CHECK(renderer.GetBackend().GetFrameIndex() == 2);
            RUNNER_CHECK(renderer.GetFrameIndex() == 0);
            std::vector<std::string> events = { "frame 0", "pass 0" };
            RUNNER_CHECK(borders.Events == events);
            RUNNER_CHECK(renderer.SubmitDirect(std::move(frame)));
            renderer.ReleaseDirect();
            RUNNER_CHECK(atlas.expired());
            renderer.Present(target, { 64, 64 }, render::Format::BGRA8);
            renderer.Finish();
            events.insert(events.end(), { "end 0", "present", "frame end 0" });
            RUNNER_CHECK(borders.Events == events);
            RUNNER_CHECK(renderer.GetFrameIndex() == 1);
            renderer.RemoveObserver(borders);
        });

        const TestCase Resolve("Only a successful observer resolve replaces the scene stretch", []
        {
            for (bool threaded : { false, true })
            {
                for (bool replace : { false, true })
                {
                    render::Renderer renderer(std::make_unique<render::NullRenderer>(), threaded);
                    Borders observer;
                    observer.Replace = replace;
                    renderer.AddObserver(observer);
                    const render::Extent size{ 640, 480 };
                    const render::Extent output{ 1280, 720 };
                    const auto source = renderer.CreateTarget({ .Size = size, .PixelFormat = render::Format::BGRA8 });
                    const auto target = renderer.CreateTarget({ .Size = output, .PixelFormat = render::Format::BGRA8 });
                    const render::SceneSample sample{ .X = 0.25f, .Y = -0.125f, .Resolve = true };
                    renderer.BeginPass(source, {}, size, true, {}, sample);
                    const auto scene = renderer.BeforeInterface(source, size, sample);
                    RUNNER_CHECK(!renderer.BeforeInterface(source, size).Source);
                    renderer.BeginPass(target, {}, output, false, scene);
                    renderer.Clear({});
                    renderer.EndPass();
                    renderer.BeginPass(target, {}, output, true);
                    renderer.Present(target, output, render::Format::BGRA8);
                    renderer.Finish();
                    std::vector<std::string> events = { "frame 0", "pass 0", "end 0", "scene 0", "resolve" };
                    if (!replace)
                        events.insert(events.end(), { "pass 1", "end 1" });
                    events.insert(events.end(), { "pass 2", "end 2", "present", "frame end 0" });
                    RUNNER_CHECK(observer.Events == events);
                    RUNNER_CHECK(observer.Passes.front().Sample.X == sample.X);
                    RUNNER_CHECK(observer.Passes.front().Sample.Y == sample.Y);
                    RUNNER_CHECK(!observer.Passes.back().Sample.Resolve);
                    renderer.RemoveObserver(observer);
                }
            }
        });

        const TestCase Passes("Clears into the same surfaces form one pass, and observers see its borders", []
        {
            CheckPasses(false);
        });

        const TestCase ThreadedPasses("Frames recorded for the render thread reach the backend and its observers in order", []
        {
            CheckPasses(true);
        });
    }
}
