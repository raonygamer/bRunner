#include <runner/shader/nv2a/SurfaceShaders.hpp>

#include <runner/shader/nv2a/ShaderInterface.hpp>

#include <runner/shader/spirv/ShaderWriter.hpp>

namespace runner::shader::nv2a
{
    namespace
    {
        // The largest 24-bit depth, which a normalized depth of 1 is.
        constexpr float DepthMaximum = 16777215.0f;

        ShaderValue sourceTexel(ShaderWriter& w)
        {
            const ShaderWriter::ID source = w.sampler(TextureSet, SurfaceSourceBinding, spv::Dim::Dim2D);
            const ShaderValue coordinates = w.load(w.input(ScalarKind::Float, 2, 0), ScalarKind::Float, 2);
            return w.sample(source, spv::Dim::Dim2D, coordinates);
        }
    }

    // Integers below 2^24 and their quotients by powers of two are exact in floats, so
    // that the bytes come out whole without integer operations.
    std::vector<std::uint32_t> writeDepthToColorShader()
    {
        ShaderWriter w(spv::ExecutionModel::Fragment);
        const ShaderValue depth = w.component(sourceTexel(w), 0);
        const ShaderValue value = w.extended(GLSLstd450Round, w.multiply(w.clamp(depth, 0.0f, 1.0f), w.constant(DepthMaximum)));
        const ShaderValue high = w.floor(w.multiply(value, w.constant(1.0f / 65536.0f)));
        const ShaderValue rest = w.subtract(value, w.multiply(high, w.constant(65536.0f)));
        const ShaderValue middle = w.floor(w.multiply(rest, w.constant(1.0f / 256.0f)));
        const ShaderValue low = w.subtract(rest, w.multiply(middle, w.constant(256.0f)));
        // Red, green, blue and alpha: the middle byte, the low one, the stencil, the high one.
        const ShaderValue bytes = w.compose({ middle, low, w.constant(0.0f), high });
        w.store(w.output(ScalarKind::Float, 4, 0), w.multiply(bytes, w.constant(1.0f / 255.0f)));
        return w.finish();
    }

    std::vector<std::uint32_t> writeColorToDepthShader()
    {
        ShaderWriter w(spv::ExecutionModel::Fragment);
        const ShaderValue bytes = w.extended(GLSLstd450Round, w.multiply(sourceTexel(w), w.constant(255.0f)));
        const ShaderValue value = w.add(w.add(w.multiply(w.component(bytes, 3), w.constant(65536.0f)), w.multiply(w.component(bytes, 0), w.constant(256.0f))), w.component(bytes, 1));
        w.store(w.builtInOutput(spv::BuiltIn::FragDepth, ScalarKind::Float, 1), w.divide(value, w.constant(DepthMaximum)));
        return w.finish();
    }

    std::vector<std::uint32_t> writeDepthCopyShader()
    {
        ShaderWriter w(spv::ExecutionModel::Fragment);
        w.store(w.builtInOutput(spv::BuiltIn::FragDepth, ScalarKind::Float, 1), w.component(sourceTexel(w), 0));
        return w.finish();
    }
}
