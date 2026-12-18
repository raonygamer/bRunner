#include <runner/shader/nv2a/DisplayShaders.hpp>

#include <runner/shader/nv2a/ShaderInterface.hpp>
#include <runner/shader/spirv/ShaderWriter.hpp>

#include <array>

namespace runner::shader::nv2a
{
    std::vector<std::uint32_t> WriteDisplayVertexShader()
    {
        ShaderWriter w(spv::ExecutionModel::Vertex);
        // Vertices 0, 1 and 2 at texture coordinates (0, 0), (2, 0) and (0, 2): the
        // triangle's part inside the target covers it once.
        const ShaderValue index = w.Load(w.BuiltInInput(spv::BuiltIn::VertexIndex, ScalarKind::Int, 1), ScalarKind::Int, 1);
        const ShaderValue two = w.ConstantInt(2);
        const ShaderValue u = w.Integer(spv::Op::OpBitwiseAnd, w.Integer(spv::Op::OpShiftLeftLogical, index, w.ConstantInt(1)), two);
        const ShaderValue v = w.Integer(spv::Op::OpBitwiseAnd, index, two);
        const ShaderValue coordinates = w.Compose({ w.ConvertToFloat(u), w.ConvertToFloat(v) });
        w.Store(w.Output(ScalarKind::Float, 2, 0), coordinates);
        // Target pixels' y grows downward, as texture coordinates' v does.
        const ShaderValue position = w.Subtract(w.Multiply(coordinates, w.Constant(2.0f)), w.Constant(1.0f));
        w.Store(w.BuiltInOutput(spv::BuiltIn::Position, ScalarKind::Float, 4), w.Compose({ position, w.Constant({ 0.0f, 1.0f }) }));
        return w.Finish();
    }

    std::vector<std::uint32_t> WriteGammaFragmentShader()
    {
        ShaderWriter w(spv::ExecutionModel::Fragment);
        const ShaderWriter::ID source = w.Sampler(TextureSet, DisplaySourceBinding, spv::Dim::Dim2D);
        const ShaderWriter::ID ramp = w.Sampler(TextureSet, DisplayRampBinding, spv::Dim::Dim2D);
        const ShaderValue coordinates = w.Load(w.Input(ScalarKind::Float, 2, 0), ScalarKind::Float, 2);
        const ShaderValue color = w.Sample(source, spv::Dim::Dim2D, coordinates);
        // Entry i of the ramp is the centre of texel i.
        constexpr float Entries = static_cast<float>(DisplayRampEntries);
        const ShaderValue entry = w.Add(w.Multiply(w.Swizzle(color, { 0, 1, 2 }), w.Constant((Entries - 1.0f) / Entries)), w.Constant(0.5f / Entries));
        const ShaderValue row = w.Constant(0.5f);
        ShaderValue channels[3];
        for (std::uint32_t channel = 0; channel < 3; channel++)
        {
            const ShaderValue looked = w.Sample(ramp, spv::Dim::Dim2D, w.Compose({ w.Component(entry, channel), row }));
            channels[channel] = w.Component(looked, channel);
        }
        w.Store(w.Output(ScalarKind::Float, 4, 0), w.Compose({ channels[0], channels[1], channels[2], w.Component(color, 3) }));
        return w.Finish();
    }

    std::vector<std::uint32_t> WriteCopyFragmentShader()
    {
        ShaderWriter w(spv::ExecutionModel::Fragment);
        const ShaderWriter::ID source = w.Sampler(TextureSet, DisplaySourceBinding, spv::Dim::Dim2D);
        const ShaderValue coordinates = w.Load(w.Input(ScalarKind::Float, 2, 0), ScalarKind::Float, 2);
        w.Store(w.Output(ScalarKind::Float, 4, 0), w.Sample(source, spv::Dim::Dim2D, coordinates));
        return w.Finish();
    }

    std::vector<std::uint32_t> WriteHDR10FragmentShader()
    {
        ShaderWriter w(spv::ExecutionModel::Fragment);
        const ShaderWriter::ID source = w.Sampler(TextureSet, DisplaySourceBinding, spv::Dim::Dim2D);
        constexpr std::array<std::uint32_t, 1> Rows = { 1 };
        const ShaderWriter::ID output = w.UniformBlock(UniformSet, FragmentConstantsBinding, Rows, "HDROutput");
        const ShaderValue settings = w.Member(output, 0, 0);
        const ShaderValue paper = w.Component(settings, 0);
        const ShaderValue peak = w.Component(settings, 1);
        const ShaderValue expand = w.Component(settings, 2);
        const ShaderValue coordinates = w.Load(w.Input(ScalarKind::Float, 2, 0), ScalarKind::Float, 2);
        // Gamma 2.2, as SDR displays show it: sRGB's linear toe would lift the darks.
        const ShaderValue linear = w.Power(w.Clamp(w.Swizzle(w.Sample(source, spv::Dim::Dim2D, coordinates), { 0, 1, 2 }), 0.0f, 1.0f), w.Constant(2.2f));
        // Inverse Reinhard on the luminance keeps hues: brighter colours gain more, and
        // white reaches the peak.
        const ShaderValue headroom = w.Maximum(w.Divide(peak, paper), w.Constant(1.0f));
        const ShaderValue luminance = w.Dot(linear, w.Constant({ 0.2126f, 0.7152f, 0.0722f }));
        const ShaderValue lift = w.Multiply(w.Multiply(expand, luminance), w.Subtract(w.Constant(1.0f), w.Divide(w.Constant(1.0f), headroom)));
        const ShaderValue graded = w.Divide(linear, w.Subtract(w.Constant(1.0f), lift));
        const ShaderValue nits = w.Minimum(w.Multiply(graded, paper), peak);
        // BT.709's primaries to BT.2020's.
        constexpr std::array<std::array<float, 3>, 3> ToBT2020 = { { { 0.6274f, 0.3293f, 0.0433f }, { 0.0691f, 0.9195f, 0.0114f }, { 0.0164f, 0.0880f, 0.8956f } } };
        ShaderValue channels[3];
        for (std::uint32_t channel = 0; channel < 3; channel++)
        {
            const auto& row = ToBT2020[channel];
            channels[channel] = w.Dot(w.Constant({ row[0], row[1], row[2] }), nits);
        }
        // SMPTE ST 2084's encoding of absolute luminance.
        const ShaderValue y = w.Power(w.Clamp(w.Divide(w.Compose({ channels[0], channels[1], channels[2] }), w.Constant(10000.0f)), 0.0f, 1.0f), w.Constant(0.1593017578125f));
        const ShaderValue pq = w.Power(w.Divide(w.Add(w.Constant(0.8359375f), w.Multiply(y, w.Constant(18.8515625f))), w.Add(w.Constant(1.0f), w.Multiply(y, w.Constant(18.6875f)))), w.Constant(78.84375f));
        w.Store(w.Output(ScalarKind::Float, 4, 0), w.Compose({ pq, w.Constant(1.0f) }));
        return w.Finish();
    }

    std::vector<std::uint32_t> WriteColourMatrixFragmentShader()
    {
        ShaderWriter w(spv::ExecutionModel::Fragment);
        const ShaderWriter::ID source = w.Sampler(TextureSet, DisplaySourceBinding, spv::Dim::Dim2D);
        constexpr std::array<std::uint32_t, 1> Rows = { 3 };
        const ShaderWriter::ID matrix = w.UniformBlock(UniformSet, FragmentConstantsBinding, Rows, "ColourMatrix");
        const ShaderValue coordinates = w.Load(w.Input(ScalarKind::Float, 2, 0), ScalarKind::Float, 2);
        const ShaderValue color = w.Sample(source, spv::Dim::Dim2D, coordinates);
        const ShaderValue rgb = w.Swizzle(color, { 0, 1, 2 });
        // Interleaved gradient noise, fixed per pixel, spreads rounding into a pattern too fine to see.
        const ShaderValue position = w.Swizzle(w.Load(w.BuiltInInput(spv::BuiltIn::FragCoord, ScalarKind::Float, 4), ScalarKind::Float, 4), { 0, 1 });
        const auto fraction = [&w](ShaderValue value)
        {
            return w.Subtract(value, w.Floor(value));
        };
        const ShaderValue noise = fraction(w.Multiply(w.Constant(52.9829189f), fraction(w.Dot(position, w.Constant({ 0.06711056f, 0.00583715f })))));
        const ShaderValue offset = w.Multiply(w.Subtract(noise, w.Constant(0.5f)), w.Component(w.Member(matrix, 0, 0), 3));
        ShaderValue channels[3];
        for (std::uint32_t channel = 0; channel < 3; channel++)
        {
            channels[channel] = w.Add(w.Dot(w.Swizzle(w.Member(matrix, 0, channel), { 0, 1, 2 }), rgb), offset);
        }
        w.Store(w.Output(ScalarKind::Float, 4, 0), w.Compose({ channels[0], channels[1], channels[2], w.Component(color, 3) }));
        return w.Finish();
    }
}
