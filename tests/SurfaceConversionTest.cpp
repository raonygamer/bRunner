#include "Check.hpp"

#include "render/vulkan/VulkanRenderer.hpp"
#include <brunner/render/Renderer.hpp>
#include <brunner/shader/nv2a/DisplayShaders.hpp>
#include <brunner/shader/nv2a/SurfaceShaders.hpp>

#include <cstdlib>
#include <memory>
#include <print>
#include <string>
#include <string_view>

namespace brunner::tests
{
    namespace
    {
        // Renders on the GPU, so it runs only where asked to: BRUNNER_TEST_GPU=1.
        bool gpuRequested()
        {
            const char* value = std::getenv("BRUNNER_TEST_GPU");
            return value && std::string_view(value) == "1";
        }

        const TestCase s_Convert("Surfaces convert between color and depth on the GPU", []
        {
            if (!gpuRequested())
            {
                std::println("skip: set BRUNNER_TEST_GPU=1 to render");
                return;
            }
            std::string failure;
            auto backend = render::VulkanRenderer::create(nullptr, true, failure);
            BRUNNER_CHECK(backend);
            if (!backend)
            {
                return;
            }
            const auto renderer = std::make_unique<render::Renderer>(std::move(backend));
            const render::Extent size{ 160, 120 };
            const render::TargetHandle color = renderer->createTarget({ .Size = size, .PixelFormat = render::Format::BGRA8 });
            const render::TargetHandle depth = renderer->createTarget({ .Size = size, .PixelFormat = render::Format::Depth24Stencil8 });
            const render::ShaderHandle vertex = renderer->createShader(render::ShaderStage::Vertex, shader::nv2a::writeDisplayVertexShader());
            const render::ShaderHandle toDepth = renderer->createShader(render::ShaderStage::Fragment, shader::nv2a::writeColorToDepthShader());
            const render::ShaderHandle toColor = renderer->createShader(render::ShaderStage::Fragment, shader::nv2a::writeDepthToColorShader());
            BRUNNER_CHECK(color && depth && vertex && toDepth && toColor);
            renderer->beginPass(color, {}, size, false);
            renderer->clear({ .Color = true, .ColorValue = { 0.5f, 0.25f, 0.0f, 1.0f }, .Area = { 0, 0, size.Width, size.Height } });
            renderer->endPass();
            // Into depth and back, as GPU::convertSurface draws them.
            for (const bool intoDepth : { true, false })
            {
                render::DrawCall call;
                call.Pipeline.VertexShader = vertex;
                call.Pipeline.FragmentShader = intoDepth ? toDepth : toColor;
                if (intoDepth)
                {
                    call.Pipeline.DepthFormat = render::Format::Depth24Stencil8;
                    call.State.DepthTest = true;
                    call.State.DepthWrite = true;
                    call.State.DepthCompare = render::CompareOperation::Always;
                }
                else
                {
                    call.Pipeline.ColorFormat = render::Format::BGRA8;
                }
                call.State.Viewport = { 0, 0, size.Width, size.Height };
                call.State.Scissor = call.State.Viewport;
                call.Count = 3;
                call.Textures[shader::nv2a::SurfaceSourceBinding - render::binding::FirstTexture].Target = intoDepth ? color : depth;
                renderer->beginPass(intoDepth ? render::TargetHandle{} : color, intoDepth ? depth : render::TargetHandle{}, size, false);
                renderer->draw(call);
                renderer->endPass();
            }
            renderer->present({}, size);
            renderer->finish();
            BRUNNER_CHECK(renderer->backend().frameIndex() == 1);
        });
    }
}
