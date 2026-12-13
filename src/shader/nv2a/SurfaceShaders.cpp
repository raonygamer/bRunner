#include <runner/shader/nv2a/SurfaceShaders.hpp>

#include <runner/shader/nv2a/ShaderInterface.hpp>

#include <runner/shader/spirv/ShaderWriter.hpp>

namespace runner::shader::nv2a
{
    /// Sampling and packing shared by the surface conversion passes.
    namespace
    {
        /// The largest 24-bit depth, which a normalized depth of 1 is.
        constexpr float DepthMaximum = 16777215.0f;

        /// Samples the bound source using the full-screen triangle's normalized coordinates.
        ///
        /// @param w Writer for the surface conversion pass.
        /// @return Four components with depth in the first component for a depth view.
        ShaderValue SourceTexel(ShaderWriter& w)
        {
            const ShaderWriter::ID source = w.Sampler(TextureSet, SurfaceSourceBinding, spv::Dim::Dim2D);
            const ShaderValue coordinates = w.Load(w.Input(ScalarKind::Float, 2, 0), ScalarKind::Float, 2);
            return w.Sample(source, spv::Dim::Dim2D, coordinates);
        }
    }

    std::vector<std::uint32_t> WriteDepthToColorShader()
    {
        ShaderWriter w(spv::ExecutionModel::Fragment);
        const ShaderValue depth = w.Component(SourceTexel(w), 0);
        const ShaderValue value = w.Extended(GLSLstd450Round, w.Multiply(w.Clamp(depth, 0.0f, 1.0f), w.Constant(DepthMaximum)));
        const ShaderValue high = w.Floor(w.Multiply(value, w.Constant(1.0f / 65536.0f)));
        const ShaderValue rest = w.Subtract(value, w.Multiply(high, w.Constant(65536.0f)));
        const ShaderValue middle = w.Floor(w.Multiply(rest, w.Constant(1.0f / 256.0f)));
        const ShaderValue low = w.Subtract(rest, w.Multiply(middle, w.Constant(256.0f)));
        // Red, green, blue and alpha: the middle byte, the low one, the stencil, the high one.
        const ShaderValue bytes = w.Compose({ middle, low, w.Constant(0.0f), high });
        w.Store(w.Output(ScalarKind::Float, 4, 0), w.Multiply(bytes, w.Constant(1.0f / 255.0f)));
        return w.Finish();
    }

    std::vector<std::uint32_t> WriteColorToDepthShader()
    {
        ShaderWriter w(spv::ExecutionModel::Fragment);
        const ShaderValue bytes = w.Extended(GLSLstd450Round, w.Multiply(SourceTexel(w), w.Constant(255.0f)));
        const ShaderValue value = w.Add(w.Add(w.Multiply(w.Component(bytes, 3), w.Constant(65536.0f)), w.Multiply(w.Component(bytes, 0), w.Constant(256.0f))), w.Component(bytes, 1));
        w.Store(w.BuiltInOutput(spv::BuiltIn::FragDepth, ScalarKind::Float, 1), w.Divide(value, w.Constant(DepthMaximum)));
        return w.Finish();
    }

    std::vector<std::uint32_t> WriteDepthCopyShader()
    {
        ShaderWriter w(spv::ExecutionModel::Fragment);
        w.Store(w.BuiltInOutput(spv::BuiltIn::FragDepth, ScalarKind::Float, 1), w.Component(SourceTexel(w), 0));
        return w.Finish();
    }
}
