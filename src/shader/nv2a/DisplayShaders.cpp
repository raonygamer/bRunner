#include <brunner/shader/nv2a/DisplayShaders.hpp>

#include <brunner/shader/nv2a/ShaderInterface.hpp>
#include <brunner/shader/spirv/ShaderWriter.hpp>

#include <array>

namespace brunner::shader::nv2a
{
    std::vector<std::uint32_t> writeDisplayVertexShader()
    {
        ShaderWriter w(spv::ExecutionModel::Vertex);
        // Vertices 0, 1 and 2 at texture coordinates (0, 0), (2, 0) and (0, 2): the
        // triangle's part inside the target covers it once.
        const ShaderValue index = w.load(w.builtInInput(spv::BuiltIn::VertexIndex, ScalarKind::Int, 1), ScalarKind::Int, 1);
        const ShaderValue two = w.constantInt(2);
        const ShaderValue u = w.integer(spv::Op::OpBitwiseAnd, w.integer(spv::Op::OpShiftLeftLogical, index, w.constantInt(1)), two);
        const ShaderValue v = w.integer(spv::Op::OpBitwiseAnd, index, two);
        const ShaderValue coordinates = w.compose({ w.convertToFloat(u), w.convertToFloat(v) });
        w.store(w.output(ScalarKind::Float, 2, 0), coordinates);
        // Target pixels' y grows downward, as texture coordinates' v does.
        const ShaderValue position = w.subtract(w.multiply(coordinates, w.constant(2.0f)), w.constant(1.0f));
        w.store(w.builtInOutput(spv::BuiltIn::Position, ScalarKind::Float, 4), w.compose({ position, w.constant({ 0.0f, 1.0f }) }));
        return w.finish();
    }

    std::vector<std::uint32_t> writeGammaFragmentShader()
    {
        ShaderWriter w(spv::ExecutionModel::Fragment);
        const ShaderWriter::ID source = w.sampler(DisplaySourceBinding, spv::Dim::Dim2D);
        const ShaderWriter::ID ramp = w.sampler(DisplayRampBinding, spv::Dim::Dim2D);
        const ShaderValue coordinates = w.load(w.input(ScalarKind::Float, 2, 0), ScalarKind::Float, 2);
        const ShaderValue color = w.sample(source, spv::Dim::Dim2D, coordinates);
        // Entry i of the ramp is the centre of texel i.
        constexpr float entries = static_cast<float>(DisplayRampEntries);
        const ShaderValue entry = w.add(w.multiply(w.swizzle(color, { 0, 1, 2 }), w.constant((entries - 1.0f) / entries)), w.constant(0.5f / entries));
        const ShaderValue row = w.constant(0.5f);
        ShaderValue channels[3];
        for (std::uint32_t channel = 0; channel < 3; channel++)
        {
            const ShaderValue looked = w.sample(ramp, spv::Dim::Dim2D, w.compose({ w.component(entry, channel), row }));
            channels[channel] = w.component(looked, channel);
        }
        w.store(w.output(ScalarKind::Float, 4, 0), w.compose({ channels[0], channels[1], channels[2], w.component(color, 3) }));
        return w.finish();
    }

    std::vector<std::uint32_t> writeColourMatrixFragmentShader()
    {
        ShaderWriter w(spv::ExecutionModel::Fragment);
        const ShaderWriter::ID source = w.sampler(DisplaySourceBinding, spv::Dim::Dim2D);
        constexpr std::array<std::uint32_t, 1> rows = { 3 };
        const ShaderWriter::ID matrix = w.uniformBlock(FragmentConstantsBinding, rows, "ColourMatrix");
        const ShaderValue coordinates = w.load(w.input(ScalarKind::Float, 2, 0), ScalarKind::Float, 2);
        const ShaderValue color = w.sample(source, spv::Dim::Dim2D, coordinates);
        const ShaderValue rgb = w.swizzle(color, { 0, 1, 2 });
        ShaderValue channels[3];
        for (std::uint32_t channel = 0; channel < 3; channel++)
        {
            channels[channel] = w.dot(w.swizzle(w.member(matrix, 0, channel), { 0, 1, 2 }), rgb);
        }
        w.store(w.output(ScalarKind::Float, 4, 0), w.compose({ channels[0], channels[1], channels[2], w.component(color, 3) }));
        return w.finish();
    }
}
