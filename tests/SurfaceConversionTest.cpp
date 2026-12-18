#include "Check.hpp"

#include "render/vulkan/VulkanRenderer.hpp"
#include <runner/render/Renderer.hpp>
#include <runner/shader/nv2a/DisplayShaders.hpp>
#include <runner/shader/nv2a/SurfaceShaders.hpp>

#include <cstdlib>
#include <memory>
#include <print>
#include <string>
#include <string_view>

namespace runner::tests
{
    namespace
    {
        // Renders on the GPU, so it runs only where asked to: RUNNER_TEST_GPU=1.
        bool IsGPURequested()
        {
            const char* value = std::getenv("RUNNER_TEST_GPU");
            return value && std::string_view(value) == "1";
        }

        const TestCase Convert("Surfaces convert between color and depth on the GPU", []
        {
            if (!IsGPURequested())
            {
                std::println("skip: set RUNNER_TEST_GPU=1 to render");
                return;
            }
            std::string failure;
            auto backend = render::VulkanRenderer::Create(nullptr, true, failure);
            RUNNER_CHECK(backend);
            if (!backend)
            {
                return;
            }
            const auto renderer = std::make_unique<render::Renderer>(std::move(backend));
            const render::Extent size{ 160, 120 };
            const render::TargetHandle color = renderer->CreateTarget({ .Size = size, .PixelFormat = render::Format::BGRA8 });
            const render::TargetHandle depth = renderer->CreateTarget({ .Size = size, .PixelFormat = render::Format::Depth24Stencil8 });
            const render::ShaderHandle vertex = renderer->CreateShader(render::ShaderStage::Vertex, shader::nv2a::WriteDisplayVertexShader());
            const render::ShaderHandle toDepth = renderer->CreateShader(render::ShaderStage::Fragment, shader::nv2a::WriteColorToDepthShader());
            const render::ShaderHandle toColor = renderer->CreateShader(render::ShaderStage::Fragment, shader::nv2a::WriteDepthToColorShader());
            RUNNER_CHECK(color && depth && vertex && toDepth && toColor);
            renderer->BeginPass(color, {}, size, false);
            renderer->Clear({ .Color = true, .ColorValue = { 0.5f, 0.25f, 0.0f, 1.0f }, .Area = { 0, 0, size.Width, size.Height } });
            renderer->EndPass();
            // Into depth and back, as GPU::ConvertSurface draws them.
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
                renderer->BeginPass(intoDepth ? render::TargetHandle{} : color, intoDepth ? depth : render::TargetHandle{}, size, false);
                renderer->Draw(call);
                renderer->EndPass();
            }
            renderer->Present({}, size, render::Format::BGRA8);
            renderer->Finish();
            RUNNER_CHECK(renderer->GetBackend().GetFrameIndex() == 1);
        });
    }
}
