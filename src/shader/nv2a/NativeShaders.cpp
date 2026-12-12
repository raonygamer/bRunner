#include <runner/shader/nv2a/NativeShaders.hpp>

#include <runner/shader/nv2a/ShaderInterface.hpp>
#include <runner/shader/spirv/ShaderWriter.hpp>

#include <array>

namespace runner::shader::nv2a
{
    std::vector<std::uint32_t> writeNativeVertexShader()
    {
        ShaderWriter w(spv::ExecutionModel::Vertex);
        constexpr std::array<std::uint32_t, 1> rows = { 1 };
        const ShaderWriter::ID transform = w.uniformBlock(UniformSet, VertexConstantsBinding, rows, "NativeTransform");
        const ShaderValue mapping = w.member(transform, 0, 0);
        const ShaderValue position = w.load(w.input(ScalarKind::Float, 2, 0), ScalarKind::Float, 2);
        const ShaderValue coordinates = w.load(w.input(ScalarKind::Float, 2, 1), ScalarKind::Float, 2);
        const ShaderValue colour = w.load(w.input(ScalarKind::Float, 4, 2), ScalarKind::Float, 4);
        // Target pixels' y grows downward, as the surface's does.
        const ShaderValue clip = w.add(w.multiply(position, w.swizzle(mapping, { 0, 1 })), w.swizzle(mapping, { 2, 3 }));
        w.store(w.builtInOutput(spv::BuiltIn::Position, ScalarKind::Float, 4), w.compose({ clip, w.constant({ 0.0f, 1.0f }) }));
        w.store(w.output(ScalarKind::Float, 2, 0), coordinates);
        w.store(w.output(ScalarKind::Float, 4, 1), colour);
        return w.finish();
    }

    std::vector<std::uint32_t> writeNativeFragmentShader()
    {
        ShaderWriter w(spv::ExecutionModel::Fragment);
        const ShaderWriter::ID image = w.sampler(TextureSet, NativeImageBinding, spv::Dim::Dim2D);
        const ShaderValue coordinates = w.load(w.input(ScalarKind::Float, 2, 0), ScalarKind::Float, 2);
        const ShaderValue colour = w.load(w.input(ScalarKind::Float, 4, 1), ScalarKind::Float, 4);
        w.store(w.output(ScalarKind::Float, 4, 0), w.multiply(w.sample(image, spv::Dim::Dim2D, coordinates), colour));
        return w.finish();
    }
}
