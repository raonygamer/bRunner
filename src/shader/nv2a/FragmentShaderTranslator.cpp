// Translates the NV2A's register combiners and texture shader stages to SPIR-V.
//
// The registers' encoding and the stages' semantics follow xemu's GLSL generator,
// hw/xbox/nv2a/pgraph/glsl/psh.c:
//   Copyright (c) 2013 espes
//   Copyright (c) 2015 Jannik Vogel
//   Copyright (c) 2025 Matt Borgerson
//   Based on Cxbx, PixelShader.cpp, Copyright (c) 2004 Aaron Robinson and Kingofc,
//   and Dxbx, uPushBuffer.pas, Copyright (c) 2007 Shadow_tj and PatrickvL.
//   Licensed under the GNU General Public License, version 2 or (at your option) 3.
// and XboxXBE-Recomp's runtime/gpu/shaders.cpp:
//   Copyright (c) 2026 TGP482, under the MIT License, whose notice is:
//   Permission is hereby granted, free of charge, to any person obtaining a copy of this
//   software and associated documentation files (the "Software"), to deal in the Software
//   without restriction, including without limitation the rights to use, copy, modify,
//   merge, publish, distribute, sublicense, and/or sell copies of the Software, and to
//   permit persons to whom the Software is furnished to do so, subject to the following
//   conditions: The above copyright notice and this permission notice shall be included in
//   all copies or substantial portions of the Software. THE SOFTWARE IS PROVIDED "AS IS",
//   WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED.
// bRunner is distributed under the GNU General Public License, version 3.

#include <runner/shader/nv2a/FragmentShaderTranslator.hpp>

#include <runner/shader/spirv/ShaderWriter.hpp>

#include <algorithm>

namespace runner::shader::nv2a
{
    namespace
    {
        using ID = ShaderWriter::ID;

        // PS_TEXTUREMODES.
        enum StageMode : std::uint32_t
        {
            ModeNone = 0x00,
            ModeProject2D = 0x01,
            ModeProject3D = 0x02,
            ModeCubeMap = 0x03,
            ModePassThrough = 0x04,
            ModeClipPlane = 0x05,
            ModeBumpEnvironment = 0x06,
            ModeBumpEnvironmentLuminance = 0x07,
            ModeDotST = 0x09,
            ModeDotZW = 0x0A,
            ModeDotReflectDiffuse = 0x0B,
            ModeDotReflectSpecular = 0x0C,
            ModeDotSTR3D = 0x0D,
            ModeDotSTRCube = 0x0E,
            ModeDependentAR = 0x0F,
            ModeDependentGB = 0x10,
            ModeDotProduct = 0x11
        };

        // Combiner registers.
        enum Register : std::uint32_t
        {
            RegisterZero = 0x0,
            RegisterFactor0 = 0x1,
            RegisterFactor1 = 0x2,
            RegisterFog = 0x3,
            RegisterDiffuse = 0x4,
            RegisterSpecular = 0x5,
            RegisterTexture0 = 0x8,
            RegisterTexture3 = 0xB,
            RegisterSpare0 = 0xC,
            RegisterSpare1 = 0xD,
            RegisterSumSpecularSpare0 = 0xE,
            RegisterProductEF = 0xF
        };

        // The final combiner reads the stage-8 constants.
        constexpr std::uint32_t FinalStage = 8;

        struct Input
        {
            std::uint32_t Register;
            // Alpha rather than color (blue in the alpha portion).
            bool Alpha;
            // PS_INPUTMAPPING, in bits 5 to 7.
            std::uint32_t Mapping;
        };

        Input ParseInput(std::uint32_t byte)
        {
            return { byte & 0xF, (byte & 0x10) != 0, byte & 0xE0 };
        }

        class FragmentTranslator
        {
        public:
            FragmentTranslator(const FragmentShaderKey& shaderKey, const MaterialLookup& materialLookup) :
                key(shaderKey),
                materials(materialLookup),
                writer(spv::ExecutionModel::Fragment)
            {
            }

            std::vector<std::uint32_t> Translate()
            {
                ShaderWriter& w = writer;
                constants = w.UniformBlock(UniformSet, FragmentConstantsBinding, FragmentConstants::Members, "FragmentConstants");
                DeclareInputs();
                for (std::uint32_t stage = 0; stage < TextureStages; stage++)
                {
                    if (key.Textures[stage] != TextureKind::None)
                    {
                        samplers[stage] = w.Sampler(TextureSet, FirstTextureBinding + stage, Dimension(key.Textures[stage]));
                    }
                }
                const ShaderValue zero = w.Constant({ 0.0f, 0.0f, 0.0f, 0.0f });
                for (std::uint32_t stage = 0; stage < TextureStages; stage++)
                {
                    texture[stage] = w.Variable(ScalarKind::Float, 4, zero);
                }
                for (std::uint32_t stage = 0; stage < TextureStages; stage++)
                {
                    Fetch(stage);
                }
                for (std::uint32_t stage = 0; stage < TextureStages; stage++)
                {
                    if ((key.AlphaKill >> stage & 1) && StageSamples(GetStageMode(key.StageProgram, stage)))
                    {
                        w.DiscardIf(w.Compare(spv::Op::OpFOrdEqual, w.Component(Texture(stage), 3), w.Constant(0.0f)));
                    }
                }
                const ShaderValue spareAlpha = GetStageMode(key.StageProgram, 0) != ModeNone ? w.Component(Texture(0), 3) : w.Constant(1.0f);
                spare0 = w.Variable(ScalarKind::Float, 4, w.Compose({ w.Constant({ 0.0f, 0.0f, 0.0f }), spareAlpha }));
                spare1 = w.Variable(ScalarKind::Float, 4, zero);
                const std::uint32_t stages = std::min<std::uint32_t>(key.CombinerControl & 0xFF, CombinerStages);
                for (std::uint32_t stage = 0; stage < stages; stage++)
                {
                    CombinerStage(stage);
                }
                ShaderValue color = FinalCombiner();
                if (key.AlphaTest)
                {
                    AlphaTest(w.Component(color, 3));
                }
                w.Store(w.Output(ScalarKind::Float, 4, 0), color);
                return w.Finish();
            }

        private:
            static spv::Dim Dimension(TextureKind kind)
            {
                switch (kind)
                {
                case TextureKind::Cube:
                    return spv::Dim::Cube;
                case TextureKind::Volume:
                    return spv::Dim::Dim3D;
                default:
                    return spv::Dim::Dim2D;
                }
            }

            void DeclareInputs()
            {
                ShaderWriter& w = writer;
                const bool flat = key.FlatShading;
                auto load = [&](std::uint32_t location, bool flatColor)
                {
                    return w.Load(w.Input(ScalarKind::Float, 4, location, flatColor), ScalarKind::Float, 4);
                };
                ShaderValue diffuseColor = load(DiffuseVarying, flat);
                ShaderValue specularColor = load(SpecularVarying, flat);
                const ShaderValue backDiffuse = load(BackDiffuseVarying, flat);
                const ShaderValue backSpecular = load(BackSpecularVarying, flat);
                for (std::uint32_t stage = 0; stage < TextureStages; stage++)
                {
                    coordinates[stage] = load(FirstTextureVarying + stage, false);
                }
                const ShaderValue fogAmount = w.Component(load(FogVarying, false), 0);
                if (key.TwoSidedLighting)
                {
                    const ShaderValue front = w.Load(w.BuiltInInput(spv::BuiltIn::FrontFacing, ScalarKind::Bool, 1), ScalarKind::Bool, 1);
                    diffuseColor = w.Select(front, diffuseColor, backDiffuse);
                    specularColor = w.Select(front, specularColor, backSpecular);
                }
                diffuse = w.Variable(ScalarKind::Float, 4, diffuseColor);
                specular = w.Variable(ScalarKind::Float, 4, specularColor);
                const ShaderValue fogColor = w.Member(constants, 3, 0u);
                fog = w.Compose({ w.Swizzle(fogColor, { 0, 1, 2 }), w.Clamp(fogAmount, 0.0f, 1.0f) });
            }

            ShaderValue Texture(std::uint32_t stage)
            {
                return writer.Load(texture[stage], ScalarKind::Float, 4);
            }

            ShaderValue Scale(std::uint32_t stage)
            {
                return writer.Swizzle(writer.Member(constants, 5, stage), { 0, 1 });
            }

            // A 2D texture's tap at normalized coordinates: through its material, one, or a
            // box of them.
            ShaderValue Tap2D(std::uint32_t stage, ShaderValue location)
            {
                if (const std::uint32_t material = key.Materials[stage])
                {
                    const MaterialWriter materialWriter = materials ? materials(material) : nullptr;
                    if (!materialWriter)
                    {
                        return writer.Constant({ 0.0f, 0.0f, 0.0f, 0.0f });
                    }
                    return materialWriter(writer, samplers[stage], location, writer.Member(constants, 9, stage));
                }
                if (key.BoxTaps >> stage & 1)
                {
                    return SampleBox(writer, samplers[stage], location, writer.Member(constants, 8, stage));
                }
                return writer.Sample(samplers[stage], spv::Dim::Dim2D, location);
            }

            // Samples stage's texture at 2D coordinates, in the way its kind needs.
            ShaderValue Sample2D(std::uint32_t stage, ShaderValue location)
            {
                ShaderWriter& w = writer;
                switch (key.Textures[stage])
                {
                case TextureKind::Normalized2D:
                    return Tap2D(stage, location);
                case TextureKind::Texel2D:
                    return Tap2D(stage, w.Multiply(location, Scale(stage)));
                case TextureKind::Cube:
                    return w.Sample(samplers[stage], spv::Dim::Cube, w.Compose({ location, w.Constant(1.0f) }));
                case TextureKind::Volume:
                    return w.Sample(samplers[stage], spv::Dim::Dim3D, w.Compose({ location, w.Constant(0.0f) }));
                case TextureKind::None:
                    break;
                }
                return w.Constant({ 0.0f, 0.0f, 0.0f, 1.0f });
            }

            ShaderValue Sample3D(std::uint32_t stage, ShaderValue location)
            {
                ShaderWriter& w = writer;
                switch (key.Textures[stage])
                {
                case TextureKind::Cube:
                    return w.Sample(samplers[stage], spv::Dim::Cube, location);
                case TextureKind::Volume:
                    return w.Sample(samplers[stage], spv::Dim::Dim3D, location);
                default:
                    return Sample2D(stage, w.Swizzle(location, { 0, 1 }));
                }
            }

            // Bytes read back as signed: b less low under 128 or high from 128, over
            // divisor.
            ShaderValue SignedBytes(ShaderValue unsignedValue, float low, float high, float divisor)
            {
                ShaderWriter& w = writer;
                const ShaderValue bytes = w.Multiply(unsignedValue, w.Constant(255.0f));
                const ShaderValue upper = w.Compare(spv::Op::OpFOrdGreaterThanEqual, bytes, w.Constant(128.0f));
                const ShaderValue offset = w.Select(upper, w.Splat(w.Constant(high), bytes.Components), w.Splat(w.Constant(low), bytes.Components));
                return w.Divide(w.Subtract(bytes, offset), w.Constant(divisor));
            }

            // A dot stage's operand: the source stage's color, raw or read back signed.
            ShaderValue DotInput(std::uint32_t mapping, std::uint32_t source)
            {
                const ShaderValue color = writer.Swizzle(Texture(source), { 0, 1, 2 });
                switch (mapping)
                {
                case 1:
                    return SignedBytes(color, 128.0f, 128.0f, 127.0f);
                case 2:
                    return SignedBytes(color, -0.5f, 255.5f, 127.5f);
                case 3:
                    return SignedBytes(color, 0.0f, 256.0f, 127.0f);
                default:
                    return color;
                }
            }

            std::uint32_t InputStage(std::uint32_t stage) const
            {
                switch (stage)
                {
                case 2:
                    return key.OtherStageInput >> 16 & 0x3;
                case 3:
                    return key.OtherStageInput >> 20 & 0x3;
                default:
                    return 0;
                }
            }

            std::uint32_t DotMapping(std::uint32_t stage) const
            {
                return stage == 0 ? 0 : key.DotMapping >> ((stage - 1) * 4) & 0x7;
            }

            ShaderValue DotProduct(std::uint32_t coordinateStage, std::uint32_t mappingStage)
            {
                return writer.Dot(writer.Swizzle(coordinates[coordinateStage], { 0, 1, 2 }), DotInput(DotMapping(mappingStage), InputStage(mappingStage)));
            }

            // An earlier stage's dot product; 0 where that stage made none.
            ShaderValue EarlierDot(std::uint32_t stage, std::uint32_t back)
            {
                if (stage < back || dot[stage - back].ID == 0)
                {
                    return writer.Constant(0.0f);
                }
                return dot[stage - back];
            }

            void Fetch(std::uint32_t stage)
            {
                ShaderWriter& w = writer;
                const ShaderValue stageCoordinates = coordinates[stage];
                const ShaderValue q = w.Component(stageCoordinates, 3);
                ShaderValue result = w.Constant({ 0.0f, 0.0f, 0.0f, 0.0f });
                switch (GetStageMode(key.StageProgram, stage))
                {
                case ModeNone:
                    result = w.Constant({ 0.0f, 0.0f, 0.0f, 1.0f });
                    break;
                case ModeProject2D:
                    result = Sample2D(stage, w.Divide(w.Swizzle(stageCoordinates, { 0, 1 }), q));
                    break;
                case ModeProject3D:
                    result = Sample3D(stage, w.Divide(w.Swizzle(stageCoordinates, { 0, 1, 2 }), q));
                    break;
                case ModeCubeMap:
                    result = Sample3D(stage, w.Swizzle(stageCoordinates, { 0, 1, 2 }));
                    break;
                case ModePassThrough:
                    result = w.Clamp(stageCoordinates, 0.0f, 1.0f);
                    break;
                case ModeClipPlane:
                    for (std::uint32_t lane = 0; lane < 4; lane++)
                    {
                        const bool killAtOrAbove = key.ClipPlaneMode >> (stage * 4 + lane) & 1;
                        w.DiscardIf(w.Compare(killAtOrAbove ? spv::Op::OpFOrdGreaterThanEqual : spv::Op::OpFOrdLessThan, w.Component(stageCoordinates, lane), w.Constant(0.0f)));
                    }
                    break;
                case ModeBumpEnvironment:
                case ModeBumpEnvironmentLuminance: {
                    const std::uint32_t source = InputStage(stage);
                    const ShaderValue delta = w.Swizzle(SignedBytes(w.Swizzle(Texture(source), { 2, 1, 0 }), 0.0f, 256.0f, 127.0f), { 0, 1 });
                    const ShaderValue matrix = w.Member(constants, 6, stage);
                    const ShaderValue offset = w.Compose({ w.Dot(w.Swizzle(matrix, { 0, 2 }), delta), w.Dot(w.Swizzle(matrix, { 1, 3 }), delta) });
                    result = Sample2D(stage, w.Add(w.Swizzle(stageCoordinates, { 0, 1 }), offset));
                    if (GetStageMode(key.StageProgram, stage) == ModeBumpEnvironmentLuminance)
                    {
                        const ShaderValue luminance = w.Member(constants, 7, stage);
                        const ShaderValue factor = w.Add(w.Multiply(w.Component(luminance, 0), w.Component(Texture(source), 0)), w.Component(luminance, 1));
                        result = w.Multiply(result, factor);
                    }
                    break;
                }
                case ModeDotST:
                    dot[stage] = DotProduct(stage, stage);
                    result = Sample2D(stage, w.Compose({ EarlierDot(stage, 1), dot[stage] }));
                    break;
                case ModeDotZW:
                case ModeDotProduct:
                    dot[stage] = DotProduct(stage, stage);
                    break;
                case ModeDotReflectDiffuse:
                    // At stage 2: stage 3's product early, for the normal.
                    dot[stage] = DotProduct(stage, stage);
                    if (stage + 1 < TextureStages)
                    {
                        const ShaderValue next = DotProduct(stage + 1, stage + 1);
                        result = Sample3D(stage, w.Compose({ EarlierDot(stage, 1), dot[stage], next }));
                    }
                    break;
                case ModeDotReflectSpecular: {
                    if (stage < 2)
                    {
                        break;
                    }
                    // At stage 3: the eye vector from the three stages' w.
                    dot[stage] = DotProduct(stage, stage);
                    const ShaderValue normal = w.Compose({ EarlierDot(stage, 2), EarlierDot(stage, 1), dot[stage] });
                    const ShaderValue eye = w.Compose({ w.Component(coordinates[stage - 2], 3), w.Component(coordinates[stage - 1], 3), w.Component(coordinates[stage], 3) });
                    const ShaderValue scaled = w.Divide(w.Multiply(w.Multiply(normal, w.Constant(2.0f)), w.Dot(normal, eye)), w.Dot(normal, normal));
                    result = Sample3D(stage, w.Subtract(scaled, eye));
                    break;
                }
                case ModeDotSTR3D:
                case ModeDotSTRCube:
                    dot[stage] = DotProduct(stage, stage);
                    result = Sample3D(stage, w.Compose({ EarlierDot(stage, 2), EarlierDot(stage, 1), dot[stage] }));
                    break;
                case ModeDependentAR:
                    result = Sample2D(stage, w.Swizzle(Texture(InputStage(stage)), { 3, 0 }));
                    break;
                case ModeDependentGB:
                    result = Sample2D(stage, w.Swizzle(Texture(InputStage(stage)), { 1, 2 }));
                    break;
                default:
                    break;
                }
                w.Store(texture[stage], result);
            }

            ShaderValue Factor(std::uint32_t member, std::uint32_t stage, std::uint32_t uniqueBit)
            {
                if (stage == FinalStage)
                {
                    return writer.Member(constants, 2, member);
                }
                const bool unique = key.CombinerControl >> uniqueBit & 1;
                return writer.Member(constants, member, unique ? stage : 0);
            }

            ShaderValue Variable(std::uint32_t reg, std::uint32_t stage)
            {
                ShaderWriter& w = writer;
                switch (reg)
                {
                case RegisterFactor0:
                    return Factor(0, stage, 12);
                case RegisterFactor1:
                    return stage == FinalStage ? w.Member(constants, 2, 1u) : Factor(1, stage, 16);
                case RegisterFog:
                    return fog;
                case RegisterDiffuse:
                    return w.Load(diffuse, ScalarKind::Float, 4);
                case RegisterSpecular:
                    return w.Load(specular, ScalarKind::Float, 4);
                case RegisterSpare0:
                    return w.Load(spare0, ScalarKind::Float, 4);
                case RegisterSpare1:
                    return w.Load(spare1, ScalarKind::Float, 4);
                case RegisterSumSpecularSpare0:
                    if (stage == FinalStage)
                    {
                        return sum;
                    }
                    break;
                case RegisterProductEF:
                    if (stage == FinalStage)
                    {
                        return product;
                    }
                    break;
                default:
                    if (reg >= RegisterTexture0 && reg <= RegisterTexture3)
                    {
                        return Texture(reg - RegisterTexture0);
                    }
                    break;
                }
                return w.Constant({ 0.0f, 0.0f, 0.0f, 0.0f });
            }

            // A combiner input: its register's color or alpha, mapped (PS_INPUTMAPPING).
            ShaderValue Input(Input in, bool alphaPortion, std::uint32_t stage)
            {
                ShaderWriter& w = writer;
                const ShaderValue whole = Variable(in.Register, stage);
                ShaderValue v;
                if (alphaPortion)
                {
                    v = w.Component(whole, in.Alpha ? 3 : 2);
                }
                else
                {
                    v = in.Alpha ? w.Splat(w.Component(whole, 3), 3) : w.Swizzle(whole, { 0, 1, 2 });
                }
                const ShaderValue positive = w.Maximum(v, w.Constant(0.0f));
                switch (in.Mapping)
                {
                case 0x00:
                    return positive;
                case 0x20:
                    return w.Subtract(w.Constant(1.0f), w.Clamp(v, 0.0f, 1.0f));
                case 0x40:
                    return w.Subtract(w.Multiply(positive, w.Constant(2.0f)), w.Constant(1.0f));
                case 0x60:
                    return w.Add(w.Multiply(positive, w.Constant(-2.0f)), w.Constant(1.0f));
                case 0x80:
                    return w.Subtract(positive, w.Constant(0.5f));
                case 0xA0:
                    return w.Add(w.Negate(positive), w.Constant(0.5f));
                case 0xC0:
                    return v;
                default:
                    return w.Negate(v);
                }
            }

            // PS_COMBINEROUTPUT's bias and shift.
            ShaderValue MapOutput(ShaderValue v, std::uint32_t mapping)
            {
                ShaderWriter& w = writer;
                switch (mapping)
                {
                case 0x08:
                    return w.Subtract(v, w.Constant(0.5f));
                case 0x10:
                    return w.Multiply(v, w.Constant(2.0f));
                case 0x18:
                    return w.Multiply(w.Subtract(v, w.Constant(0.5f)), w.Constant(2.0f));
                case 0x20:
                    return w.Multiply(v, w.Constant(4.0f));
                case 0x30:
                    return w.Divide(v, w.Constant(2.0f));
                default:
                    return v;
                }
            }

            ID Destination(std::uint32_t reg)
            {
                switch (reg)
                {
                case RegisterDiffuse:
                    return diffuse;
                case RegisterSpecular:
                    return specular;
                case RegisterSpare0:
                    return spare0;
                case RegisterSpare1:
                    return spare1;
                default:
                    return reg >= RegisterTexture0 && reg <= RegisterTexture3 ? texture[reg - RegisterTexture0] : 0;
                }
            }

            struct Write
            {
                ID Destination;
                ShaderValue Value;
                std::uint32_t Mask;
            };

            // One portion of a stage, whose writes come back to the caller: both portions
            // read the registers before either writes.
            void Portion(std::uint32_t inputs, std::uint32_t outputs, bool alpha, std::uint32_t stage, std::vector<Write>& writes)
            {
                ShaderWriter& w = writer;
                const ShaderValue a = Input(ParseInput(inputs >> 24), alpha, stage);
                const ShaderValue b = Input(ParseInput(inputs >> 16 & 0xFF), alpha, stage);
                const ShaderValue c = Input(ParseInput(inputs >> 8 & 0xFF), alpha, stage);
                const ShaderValue d = Input(ParseInput(inputs & 0xFF), alpha, stage);
                const std::uint32_t flags = outputs >> 12;
                const std::uint32_t mapping = flags & 0x38;
                const std::uint32_t components = alpha ? 1 : 3;
                const ShaderValue abRaw = w.Resize(flags & 2 ? w.Dot(a, b) : w.Multiply(a, b), components);
                const ShaderValue cdRaw = w.Resize(flags & 1 ? w.Dot(c, d) : w.Multiply(c, d), components);
                const ShaderValue ab = w.Clamp(MapOutput(abRaw, mapping), -1.0f, 1.0f);
                const ShaderValue cd = w.Clamp(MapOutput(cdRaw, mapping), -1.0f, 1.0f);
                ShaderValue combined;
                if (flags & 4)
                {
                    const ShaderValue spareAlpha = w.Component(w.Load(spare0, ScalarKind::Float, 4), 3);
                    ShaderValue condition;
                    if (key.CombinerControl >> 8 & 1)
                    {
                        condition = w.Compare(spv::Op::OpFOrdGreaterThanEqual, spareAlpha, w.Constant(0.5f));
                    }
                    else
                    {
                        const ShaderValue bits = w.ConvertToInt(w.Multiply(spareAlpha, w.Constant(255.0f)));
                        condition = w.Compare(spv::Op::OpIEqual, w.Integer(spv::Op::OpBitwiseAnd, bits, w.ConstantInt(1)), w.ConstantInt(1));
                    }
                    combined = w.Select(condition, cdRaw, abRaw);
                }
                else
                {
                    combined = w.Add(abRaw, cdRaw);
                }
                combined = w.Clamp(MapOutput(combined, mapping), -1.0f, 1.0f);
                auto record = [&](std::uint32_t reg, ShaderValue value)
                {
                    if (const ID target = Destination(reg))
                    {
                        if (alpha)
                        {
                            writes.push_back({ target, w.Splat(value, 4), 0x1 });
                        }
                        else
                        {
                            writes.push_back({ target, w.Compose({ value, w.Constant(0.0f) }), 0xE });
                        }
                    }
                };
                const std::uint32_t abTarget = outputs >> 4 & 0xF;
                const std::uint32_t cdTarget = outputs & 0xF;
                record(abTarget, ab);
                if (!alpha && (flags & 0x80) && Destination(abTarget))
                {
                    writes.push_back({ Destination(abTarget), w.Splat(w.Component(ab, 2), 4), 0x1 });
                }
                record(cdTarget, cd);
                if (!alpha && (flags & 0x40) && Destination(cdTarget))
                {
                    writes.push_back({ Destination(cdTarget), w.Splat(w.Component(cd, 2), 4), 0x1 });
                }
                record(outputs >> 8 & 0xF, combined);
            }

            void CombinerStage(std::uint32_t stage)
            {
                std::vector<Write> writes;
                Portion(key.ColorInputs[stage], key.ColorOutputs[stage], false, stage, writes);
                Portion(key.AlphaInputs[stage], key.AlphaOutputs[stage], true, stage, writes);
                for (const Write& write : writes)
                {
                    writer.StoreMasked(write.Destination, write.Value, write.Mask);
                }
            }

            ShaderValue FinalCombiner()
            {
                ShaderWriter& w = writer;
                if (key.FinalInputs0 == 0 && key.FinalInputs1 == 0)
                {
                    // Without a final combiner, the result is r0, fogged.
                    const ShaderValue spare = w.Load(spare0, ScalarKind::Float, 4);
                    const ShaderValue rgb = w.Mix(w.Swizzle(fog, { 0, 1, 2 }), w.Clamp(w.Swizzle(spare, { 0, 1, 2 }), 0.0f, 1.0f), w.Component(fog, 3));
                    return w.Compose({ rgb, w.Clamp(w.Component(spare, 3), 0.0f, 1.0f) });
                }
                const std::uint32_t flags = key.FinalInputs1 & 0xFF;
                ShaderValue specularColor = w.Swizzle(w.Load(specular, ScalarKind::Float, 4), { 0, 1, 2 });
                ShaderValue spare = w.Swizzle(w.Load(spare0, ScalarKind::Float, 4), { 0, 1, 2 });
                if (flags & 0x40)
                {
                    specularColor = w.Subtract(w.Constant(1.0f), specularColor);
                }
                if (flags & 0x20)
                {
                    spare = w.Subtract(w.Constant(1.0f), spare);
                }
                ShaderValue sumColor = w.Add(specularColor, spare);
                if (flags & 0x80)
                {
                    sumColor = w.Clamp(sumColor, 0.0f, 1.0f);
                }
                sum = w.Compose({ sumColor, w.Constant(0.0f) });
                const ShaderValue e = Input(ParseInput(key.FinalInputs1 >> 24), false, FinalStage);
                const ShaderValue f = Input(ParseInput(key.FinalInputs1 >> 16 & 0xFF), false, FinalStage);
                product = w.Compose({ w.Multiply(e, f), w.Constant(0.0f) });
                const ShaderValue a = Input(ParseInput(key.FinalInputs0 >> 24), false, FinalStage);
                const ShaderValue b = Input(ParseInput(key.FinalInputs0 >> 16 & 0xFF), false, FinalStage);
                const ShaderValue c = Input(ParseInput(key.FinalInputs0 >> 8 & 0xFF), false, FinalStage);
                const ShaderValue d = Input(ParseInput(key.FinalInputs0 & 0xFF), false, FinalStage);
                const ShaderValue g = Input(ParseInput(key.FinalInputs1 >> 8 & 0xFF), true, FinalStage);
                const ShaderValue rgb = w.Add(d, w.Mix(c, b, a));
                return w.Compose({ w.Clamp(rgb, 0.0f, 1.0f), w.Clamp(g, 0.0f, 1.0f) });
            }

            void AlphaTest(ShaderValue alpha)
            {
                ShaderWriter& w = writer;
                const ShaderValue value = w.Extended(GLSLstd450Round, w.Multiply(alpha, w.Constant(255.0f)));
                const ShaderValue reference = w.Component(w.Member(constants, 4, 0u), 0);
                spv::Op passes = spv::Op::OpNop;
                switch (key.AlphaFunction)
                {
                case 0:
                    w.DiscardIf(w.ConstantBool(true));
                    return;
                case 1:
                    passes = spv::Op::OpFOrdLessThan;
                    break;
                case 2:
                    passes = spv::Op::OpFOrdEqual;
                    break;
                case 3:
                    passes = spv::Op::OpFOrdLessThanEqual;
                    break;
                case 4:
                    passes = spv::Op::OpFOrdGreaterThan;
                    break;
                case 5:
                    passes = spv::Op::OpFOrdNotEqual;
                    break;
                case 6:
                    passes = spv::Op::OpFOrdGreaterThanEqual;
                    break;
                default:
                    return;
                }
                w.DiscardIf(w.LogicalNot(w.Compare(passes, value, reference)));
            }

            const FragmentShaderKey& key;
            const MaterialLookup& materials;
            ShaderWriter writer;
            ID constants = 0;
            std::array<ID, TextureStages> samplers{};
            std::array<ShaderValue, TextureStages> coordinates{};
            std::array<ID, TextureStages> texture{};
            std::array<ShaderValue, TextureStages> dot{};
            ID diffuse = 0;
            ID specular = 0;
            ID spare0 = 0;
            ID spare1 = 0;
            ShaderValue fog;
            ShaderValue sum;
            ShaderValue product;
        };
    }

    std::size_t FragmentShaderKeyHash::operator()(const FragmentShaderKey& key) const noexcept
    {
        std::size_t hash = 0xCBF29CE484222325ull;
        auto mix = [&](std::uint64_t value)
        {
            hash = (hash ^ value) * 0x100000001B3ull;
        };
        mix(key.CombinerControl);
        for (std::uint32_t i = 0; i < CombinerStages; i++)
        {
            mix(static_cast<std::uint64_t>(key.ColorInputs[i]) << 32 | key.ColorOutputs[i]);
            mix(static_cast<std::uint64_t>(key.AlphaInputs[i]) << 32 | key.AlphaOutputs[i]);
        }
        mix(static_cast<std::uint64_t>(key.FinalInputs0) << 32 | key.FinalInputs1);
        mix(static_cast<std::uint64_t>(key.StageProgram) << 32 | key.OtherStageInput);
        mix(static_cast<std::uint64_t>(key.DotMapping) << 32 | key.ClipPlaneMode);
        std::uint64_t small = key.AlphaKill | key.AlphaTest << 8 | static_cast<std::uint64_t>(key.AlphaFunction) << 9 | static_cast<std::uint64_t>(key.FlatShading) << 12 | static_cast<std::uint64_t>(key.TwoSidedLighting) << 13 | static_cast<std::uint64_t>(key.BoxTaps) << 32;
        for (std::uint32_t i = 0; i < TextureStages; i++)
        {
            small |= static_cast<std::uint64_t>(key.Textures[i]) << (16 + i * 4);
        }
        mix(small);
        for (const std::uint32_t material : key.Materials)
        {
            mix(material);
        }
        return hash;
    }

    ShaderValue SampleBox(ShaderWriter& writer, ShaderWriter::ID sampler, ShaderValue coordinates, ShaderValue spread)
    {
        ShaderWriter& w = writer;
        const ShaderValue step = w.Swizzle(spread, { 0, 1 });
        const ShaderValue count = w.Component(spread, 2);
        const ShaderValue taps = w.ConvertToInt(count);
        // The first tap's offset in steps, which centres the box on the coordinates.
        const ShaderValue first = w.Multiply(w.Subtract(count, w.Constant(1.0f)), w.Constant(-0.5f));
        const ID sum = w.Variable(ScalarKind::Float, 4, w.Constant({ 0.0f, 0.0f, 0.0f, 0.0f }));
        w.Loop(taps, [&](ShaderValue y)
        {
            const ShaderValue row = w.Add(first, w.ConvertToFloat(y));
            w.Loop(taps, [&](ShaderValue x)
            {
                const ShaderValue offset = w.Multiply(w.Compose({ w.Add(first, w.ConvertToFloat(x)), row }), step);
                w.Store(sum, w.Add(w.Load(sum, ScalarKind::Float, 4), w.Sample(sampler, spv::Dim::Dim2D, w.Add(coordinates, offset))));
            });
        });
        return w.Divide(w.Load(sum, ScalarKind::Float, 4), w.Multiply(count, count));
    }

    bool StageSamples(std::uint32_t mode) noexcept
    {
        switch (mode)
        {
        case ModeNone:
        case ModePassThrough:
        case ModeClipPlane:
        case ModeDotZW:
        case ModeDotProduct:
            return false;
        default:
            return true;
        }
    }

    std::vector<std::uint32_t> TranslateFragmentShader(const FragmentShaderKey& key, const MaterialLookup& materials)
    {
        return FragmentTranslator(key, materials).Translate();
    }
}
