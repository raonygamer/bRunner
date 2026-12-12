#include <runner/shader/nv2a/DisplayShaders.hpp>

#include <runner/shader/nv2a/ShaderInterface.hpp>
#include <runner/shader/spirv/ShaderWriter.hpp>

#include <array>

namespace runner::shader::nv2a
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
        const ShaderWriter::ID source = w.sampler(TextureSet, DisplaySourceBinding, spv::Dim::Dim2D);
        const ShaderWriter::ID ramp = w.sampler(TextureSet, DisplayRampBinding, spv::Dim::Dim2D);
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

    std::vector<std::uint32_t> writeCopyFragmentShader()
    {
        ShaderWriter w(spv::ExecutionModel::Fragment);
        const ShaderWriter::ID source = w.sampler(TextureSet, DisplaySourceBinding, spv::Dim::Dim2D);
        const ShaderValue coordinates = w.load(w.input(ScalarKind::Float, 2, 0), ScalarKind::Float, 2);
        w.store(w.output(ScalarKind::Float, 4, 0), w.sample(source, spv::Dim::Dim2D, coordinates));
        return w.finish();
    }

    std::vector<std::uint32_t> writeHDR10FragmentShader()
    {
        ShaderWriter w(spv::ExecutionModel::Fragment);
        const ShaderWriter::ID source = w.sampler(TextureSet, DisplaySourceBinding, spv::Dim::Dim2D);
        constexpr std::array<std::uint32_t, 1> rows = { 1 };
        const ShaderWriter::ID output = w.uniformBlock(UniformSet, FragmentConstantsBinding, rows, "HDROutput");
        const ShaderValue settings = w.member(output, 0, 0);
        const ShaderValue paper = w.component(settings, 0);
        const ShaderValue peak = w.component(settings, 1);
        const ShaderValue expand = w.component(settings, 2);
        const ShaderValue coordinates = w.load(w.input(ScalarKind::Float, 2, 0), ScalarKind::Float, 2);
        // Gamma 2.2, as SDR displays show it: sRGB's linear toe would lift the darks.
        const ShaderValue linear = w.power(w.clamp(w.swizzle(w.sample(source, spv::Dim::Dim2D, coordinates), { 0, 1, 2 }), 0.0f, 1.0f), w.constant(2.2f));
        // Inverse Reinhard on the luminance keeps hues: brighter colours gain more, and
        // white reaches the peak.
        const ShaderValue headroom = w.maximum(w.divide(peak, paper), w.constant(1.0f));
        const ShaderValue luminance = w.dot(linear, w.constant({ 0.2126f, 0.7152f, 0.0722f }));
        const ShaderValue lift = w.multiply(w.multiply(expand, luminance), w.subtract(w.constant(1.0f), w.divide(w.constant(1.0f), headroom)));
        const ShaderValue graded = w.divide(linear, w.subtract(w.constant(1.0f), lift));
        const ShaderValue nits = w.minimum(w.multiply(graded, paper), peak);
        // BT.709's primaries to BT.2020's.
        constexpr std::array<std::array<float, 3>, 3> toBT2020 = { { { 0.6274f, 0.3293f, 0.0433f }, { 0.0691f, 0.9195f, 0.0114f }, { 0.0164f, 0.0880f, 0.8956f } } };
        ShaderValue channels[3];
        for (std::uint32_t channel = 0; channel < 3; channel++)
        {
            const auto& row = toBT2020[channel];
            channels[channel] = w.dot(w.constant({ row[0], row[1], row[2] }), nits);
        }
        // SMPTE ST 2084's encoding of absolute luminance.
        const ShaderValue y = w.power(w.clamp(w.divide(w.compose({ channels[0], channels[1], channels[2] }), w.constant(10000.0f)), 0.0f, 1.0f), w.constant(0.1593017578125f));
        const ShaderValue pq = w.power(w.divide(w.add(w.constant(0.8359375f), w.multiply(y, w.constant(18.8515625f))), w.add(w.constant(1.0f), w.multiply(y, w.constant(18.6875f)))), w.constant(78.84375f));
        w.store(w.output(ScalarKind::Float, 4, 0), w.compose({ pq, w.constant(1.0f) }));
        return w.finish();
    }

    std::vector<std::uint32_t> writeColourMatrixFragmentShader()
    {
        ShaderWriter w(spv::ExecutionModel::Fragment);
        const ShaderWriter::ID source = w.sampler(TextureSet, DisplaySourceBinding, spv::Dim::Dim2D);
        constexpr std::array<std::uint32_t, 1> rows = { 3 };
        const ShaderWriter::ID matrix = w.uniformBlock(UniformSet, FragmentConstantsBinding, rows, "ColourMatrix");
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
