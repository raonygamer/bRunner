#include "Check.hpp"
#include "SPIRVValidation.hpp"
#include "render/null/NullRenderer.hpp"

#include <runner/nv2a/ShaderCache.hpp>
#include <runner/shader/nv2a/DisplayShaders.hpp>
#include <runner/shader/nv2a/FragmentShaderTranslator.hpp>
#include <runner/shader/nv2a/GeneralShaders.hpp>
#include <runner/shader/nv2a/SurfaceShaders.hpp>
#include <runner/shader/nv2a/VertexShaderTranslator.hpp>

#include <format>
#include <memory>

namespace runner::tests
{
    namespace
    {
        using namespace shader::nv2a;
        using shader::ShaderValue;
        using shader::ShaderWriter;

        // The program BLACK's Direct3D library loads for its screen-space draws, as its
        // logo and video draws push it.
        const std::vector<VertexInstruction> ScreenSpaceProgram = {
            { 0x00000000, 0x0077E01A, 0x08361068, 0x3070E800 },
            { 0x00000000, 0x0037E0FF, 0x0C36106C, 0x20701800 },
            { 0x00000000, 0x0020021B, 0x0836106C, 0x2070F848 },
            { 0x00000000, 0x0020041B, 0x0836106C, 0x2070F819 },
        };

        const TestCase Program("A vertex program translates to a valid vertex shader", []
        {
            VertexShaderKey key;
            key.Program = true;
            key.Instructions = VertexProgram(ScreenSpaceProgram, 0);
            RUNNER_CHECK(key.Instructions.size() == 4);
            const std::uint16_t inputs = VertexShaderInputs(key);
            RUNNER_CHECK(inputs != 0);
            key.ArrayInputs = inputs;
            RUNNER_CHECK(IsValid(TranslateVertexShader(key), "vertex-program"));
            key.ArrayInputs = 0;
            RUNNER_CHECK(IsValid(TranslateVertexShader(key), "vertex-program-inline"));
        });

        /// Each draw reads the current slots and starts with fresh state while keeping room for the program.
        const TestCase ProgramStorage("Vertex program storage survives changes in length, start and draw state", []
        {
            auto slots = ScreenSpaceProgram;
            slots.push_back(slots.front());
            VertexShaderKey key;
            key.BeginProgram(slots, 0);
            RUNNER_CHECK(key.Instructions == ScreenSpaceProgram);
            const auto* storage = key.Instructions.data();
            key.ArrayInputs = 0xFFFF;
            key.Decode[0] = AttributeDecode::Packed;
            key.Fog = FogFunction::Linear;
            key.FlatShading = true;
            slots[1][3] |= 1;
            key.BeginProgram(slots, 1);
            const VertexShaderKey shortened{ .Program = true, .Instructions = { slots[1] } };
            RUNNER_CHECK(key == shortened);
            RUNNER_CHECK(key.Instructions.data() == storage);
            key.BeginProgram(slots, 4);
            RUNNER_CHECK(key.Instructions == std::vector<VertexInstruction>{ slots.back() });
            key.BeginProgram(slots, 5);
            RUNNER_CHECK(key.Program && key.Instructions.empty());
            key.BeginProgram(ScreenSpaceProgram, 0);
            RUNNER_CHECK(key.Instructions == ScreenSpaceProgram);
            RUNNER_CHECK(key.Instructions.data() == storage);
        });

        /// The previous draw's keys belong to the cache, independent of the caller's storage.
        const TestCase RepeatedShaders("Consecutive draws reuse only identical shader keys", []
        {
            render::Renderer renderer(std::make_unique<render::NullRenderer>(), false);
            nv2a::ShaderCache cache(renderer);
            VertexShaderKey vertex;
            vertex.Program = true;
            vertex.Instructions = ScreenSpaceProgram;
            FragmentShaderKey fragment;
            const auto vs = cache.VertexShader(vertex).Specialized;
            const auto fs = cache.FragmentShader(fragment).Specialized;
            RUNNER_CHECK(vs && fs);
            RUNNER_CHECK(cache.VertexShader(vertex).Specialized == vs);
            RUNNER_CHECK(cache.FragmentShader(fragment).Specialized == fs);
            vertex.Instructions.pop_back();
            RUNNER_CHECK(cache.VertexShader(vertex).Specialized != vs);
            RUNNER_CHECK(cache.FragmentShader(fragment).Specialized == fs);
            vertex.Instructions = ScreenSpaceProgram;
            fragment.TwoSidedLighting = true;
            RUNNER_CHECK(cache.FragmentShader(fragment).Specialized != fs);
            RUNNER_CHECK(cache.VertexShader(vertex).Specialized == vs);
            fragment.TwoSidedLighting = false;
            RUNNER_CHECK(cache.FragmentShader(fragment).Specialized == fs);
        });

        const TestCase EveryOperation("Every MAC and ILU operation translates", []
        {
            VertexShaderKey key;
            key.Program = true;
            // MAC n writing R1, ILU n writing oD0, reading v0, c[96] relatively and R2.
            for (std::uint32_t op = 1; op <= 13; op++)
            {
                const std::uint32_t ilu = op <= 7 ? op : 0;
                const VertexInstruction instruction = {
                    0,
                    ilu << 25 | op << 21 | 96u << 13 | 0x1Bu,
                    0x1u << 26 | 0x2u << 28 | 0x2u << 11 | 0x1Bu << 17,
                    0x3u << 28 | 0xFu << 24 | 1u << 20 | 0xFu << 16 | 0xFu << 12 | 1u << 11 | 3u << 3 | (ilu ? 1u : 0u) << 2 | 1u << 1,
                };
                key.Instructions.push_back(instruction);
            }
            key.Instructions.back()[3] |= 1;
            key.ArrayInputs = VertexShaderInputs(key);
            key.Decode[0] = AttributeDecode::Packed;
            key.Fog = FogFunction::ExponentialSquaredAbsolute;
            RUNNER_CHECK(IsValid(TranslateVertexShader(key), "vertex-operations"));
        });

        const TestCase FixedFunction("The fixed-function vertex state translates", []
        {
            VertexShaderKey key;
            key.ArrayInputs = 0x1219;
            key.Decode[9] = AttributeDecode::ForceW1;
            key.TextureMatrices = 0x3;
            for (const FogSource source : { FogSource::SpecularAlpha, FogSource::Radial, FogSource::AbsolutePlanar, FogSource::FogCoordinate })
            {
                key.Fog = FogFunction::Linear;
                key.FogFrom = source;
                key.FlatShading = source == FogSource::Radial;
                RUNNER_CHECK(IsValid(TranslateVertexShader(key), std::format("vertex-fixed-{}", static_cast<int>(source))));
            }
        });

        const TestCase Combiners("Combiners and texture stages translate to valid fragment shaders", []
        {
            // The logo's: t0 times the diffuse color, then the final combiner's default.
            FragmentShaderKey key;
            key.CombinerControl = 0x1;
            key.ColorInputs[0] = 0x08040000 | 0x20 << 8 | 0x20;
            key.ColorOutputs[0] = 0x0C00;
            key.AlphaInputs[0] = 0x18140000;
            key.AlphaOutputs[0] = 0x0C00;
            key.StageProgram = 0x1;
            key.Textures[0] = TextureKind::Texel2D;
            key.AlphaTest = true;
            key.AlphaFunction = 4;
            RUNNER_CHECK(IsValid(TranslateFragmentShader(key), "fragment-logo"));

            // The same, its texture a target read as a box of taps, in texels and not.
            key.BoxTaps = 0x1;
            RUNNER_CHECK(IsValid(TranslateFragmentShader(key), "fragment-box-texels"));
            key.Textures[0] = TextureKind::Normalized2D;
            RUNNER_CHECK(IsValid(TranslateFragmentShader(key), "fragment-box"));

            // Through a material that reads its data texture's texels, size and the
            // coordinates' derivatives.
            key.BoxTaps = 0;
            key.Materials[0] = 1;
            const MaterialLookup materials = [](std::uint32_t material) -> MaterialWriter
            {
                if (material != 1)
                {
                    return nullptr;
                }
                return [](ShaderWriter& w, ShaderWriter::ID sampler, ShaderValue coordinates, ShaderValue parameters)
                {
                    const ShaderValue size = w.ConvertToFloat(w.QuerySize(sampler));
                    const ShaderValue texel = w.Fetch(sampler, w.ConvertToInt(w.Floor(w.Multiply(coordinates, size))));
                    const ShaderValue footprint = w.Add(w.Absolute(w.DerivativeX(coordinates)), w.Absolute(w.DerivativeY(coordinates)));
                    const ShaderValue art = w.SampleLevel(sampler, spv::Dim::Dim2D, coordinates, 0.0f);
                    const ShaderValue edge = w.SmoothStep(w.Constant(0.0f), w.Constant(1.0f), w.SquareRoot(w.Component(footprint, 0)));
                    const ShaderValue word = w.Round(w.Multiply(texel, w.Constant(255.0f)));
                    return w.Mix(art, w.Multiply(word, w.Sign(w.Component(parameters, 0))), edge);
                };
            };
            RUNNER_CHECK(IsValid(TranslateFragmentShader(key, materials), "fragment-material"));
            RUNNER_CHECK(IsValid(TranslateFragmentShader(key), "fragment-material-missing"));

            // Every stage mode, each with the texture kind it samples, and a full combiner.
            for (std::uint32_t mode = 0; mode <= 0x11; mode++)
            {
                FragmentShaderKey modes;
                modes.CombinerControl = 0x8 | 0x100 | 0x1000 | 0x10000;
                for (std::uint32_t stage = 0; stage < CombinerStages; stage++)
                {
                    modes.ColorInputs[stage] = 0x0C0D0809 + stage;
                    modes.ColorOutputs[stage] = 0xC0 | 0xD << 8 | 0x7 << 12 | 0x80 << 12;
                    modes.AlphaInputs[stage] = 0x1C1D1819;
                    modes.AlphaOutputs[stage] = 0xC | 0x4 << 12;
                }
                modes.FinalInputs0 = 0x0E0F0C04;
                modes.FinalInputs1 = 0x0D051C00 | 0xE0;
                std::uint32_t stage = 1;
                if (mode >= 0xC)
                {
                    stage = 3;
                }
                else if (mode >= 9)
                {
                    stage = 2;
                }
                modes.StageProgram = 0x1 | 0x1 << 5 | mode << (stage * 5);
                modes.DotMapping = 0x321;
                modes.OtherStageInput = 0x100000;
                modes.ClipPlaneMode = 0xA5A5;
                modes.AlphaKill = 0xF;
                modes.TwoSidedLighting = true;
                for (std::uint32_t i = 0; i < TextureStages; i++)
                {
                    modes.Textures[i] = TextureKind::Normalized2D;
                }
                if (mode == 0x2 || mode == 0xD)
                {
                    modes.Textures[stage] = TextureKind::Volume;
                }
                else if (mode == 0x3 || mode == 0xB || mode == 0xC || mode == 0xE)
                {
                    modes.Textures[stage] = TextureKind::Cube;
                }
                RUNNER_CHECK(IsValid(TranslateFragmentShader(modes), std::format("fragment-mode-{:x}", mode)));
            }
        });

        const TestCase General("The general shaders of every variant are valid", []
        {
            RUNNER_CHECK(IsValid(WriteGeneralVertexShader({ .FlatShading = false }), "general-vertex"));
            RUNNER_CHECK(IsValid(WriteGeneralVertexShader({ .FlatShading = true }), "general-vertex-flat"));
            for (const TextureKind kind : { TextureKind::Normalized2D, TextureKind::Cube, TextureKind::Volume })
            {
                GeneralFragmentVariant variant{ .FlatShading = kind == TextureKind::Cube };
                variant.Dimensions.fill(TextureKind::Normalized2D);
                variant.Dimensions[3] = kind;
                RUNNER_CHECK(IsValid(WriteGeneralFragmentShader(variant), std::format("general-fragment-{}", static_cast<int>(kind))));
            }
        });

        const TestCase Display("The display's shaders are valid", []
        {
            RUNNER_CHECK(IsValid(WriteDisplayVertexShader(), "display-vertex"));
            RUNNER_CHECK(IsValid(WriteGammaFragmentShader(), "display-gamma"));
        });

        const TestCase Surface("The surface conversions' shaders are valid", []
        {
            RUNNER_CHECK(IsValid(WriteDepthToColorShader(), "surface-depth-to-color"));
            RUNNER_CHECK(IsValid(WriteColorToDepthShader(), "surface-color-to-depth"));
            RUNNER_CHECK(IsValid(WriteDepthCopyShader(), "surface-depth-copy"));
        });
    }
}
