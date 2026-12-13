#include "Check.hpp"
#include "SPIRVValidation.hpp"

#include <runner/shader/spirv/SPIRVBuilder.hpp>

#include <array>
#include <cstdint>
#include <vector>

namespace runner::tests
{
    namespace
    {
        using shader::SPIRVBuilder;
        using ID = SPIRVBuilder::ID;

        // A vertex shader that scales its position by a constant and passes its color on.
        std::vector<std::uint32_t> GetVertexShader()
        {
            SPIRVBuilder builder;
            builder.Capability(spv::Capability::Shader);
            const ID floatType = builder.TypeFloat();
            const ID vec4 = builder.TypeVector(floatType, 4);
            const ID inputVec4 = builder.TypePointer(spv::StorageClass::Input, vec4);
            const ID outputVec4 = builder.TypePointer(spv::StorageClass::Output, vec4);

            const ID position = builder.GlobalVariable(inputVec4, spv::StorageClass::Input);
            const ID color = builder.GlobalVariable(inputVec4, spv::StorageClass::Input);
            const ID outPosition = builder.GlobalVariable(outputVec4, spv::StorageClass::Output);
            const ID outColor = builder.GlobalVariable(outputVec4, spv::StorageClass::Output);
            builder.Decorate(position, spv::Decoration::Location, { 0 });
            builder.Decorate(color, spv::Decoration::Location, { 1 });
            builder.Decorate(outPosition, spv::Decoration::BuiltIn, { static_cast<std::uint32_t>(spv::BuiltIn::Position) });
            builder.Decorate(outColor, spv::Decoration::Location, { 0 });
            builder.Name(position, "position");

            const ID voidType = builder.TypeVoid();
            const ID main = builder.BeginFunction(voidType, builder.TypeFunction(voidType));
            const ID scratch = builder.FunctionVariable(builder.TypePointer(spv::StorageClass::Function, vec4));
            const ID loaded = builder.Op(spv::Op::OpLoad, vec4, { position });
            const ID half = builder.ConstantFloat(0.5f);
            const std::array<ID, 4> halves = { half, half, half, builder.ConstantFloat(1.0f) };
            const ID scale = builder.ConstantComposite(vec4, halves);
            const ID scaled = builder.Op(spv::Op::OpFMul, vec4, { loaded, scale });
            builder.OpVoid(spv::Op::OpStore, { scratch, scaled });
            const ID clamped = builder.GLSL(vec4, GLSLstd450FClamp, { builder.Op(spv::Op::OpLoad, vec4, { scratch }), builder.ConstantComposite(vec4, std::array{ builder.ConstantFloat(-1.0f), builder.ConstantFloat(-1.0f), builder.ConstantFloat(-1.0f), builder.ConstantFloat(-1.0f) }), builder.ConstantComposite(vec4, std::array{ builder.ConstantFloat(1.0f), builder.ConstantFloat(1.0f), builder.ConstantFloat(1.0f), builder.ConstantFloat(1.0f) }) });
            builder.OpVoid(spv::Op::OpStore, { outPosition, clamped });
            builder.OpVoid(spv::Op::OpStore, { outColor, builder.Op(spv::Op::OpLoad, vec4, { color }) });
            builder.OpVoid(spv::Op::OpReturn);
            builder.EndFunction();
            const std::array<ID, 4> interface = { position, color, outPosition, outColor };
            builder.EntryPoint(spv::ExecutionModel::Vertex, main, "main", interface);
            return builder.Finish();
        }

        // A fragment shader with a branch, writing its input color or black.
        std::vector<std::uint32_t> GetFragmentShader()
        {
            SPIRVBuilder builder;
            builder.Capability(spv::Capability::Shader);
            const ID floatType = builder.TypeFloat();
            const ID vec4 = builder.TypeVector(floatType, 4);
            const ID color = builder.GlobalVariable(builder.TypePointer(spv::StorageClass::Input, vec4), spv::StorageClass::Input);
            const ID target = builder.GlobalVariable(builder.TypePointer(spv::StorageClass::Output, vec4), spv::StorageClass::Output);
            builder.Decorate(color, spv::Decoration::Location, { 0 });
            builder.Decorate(target, spv::Decoration::Location, { 0 });

            const ID voidType = builder.TypeVoid();
            const ID main = builder.BeginFunction(voidType, builder.TypeFunction(voidType));
            const ID loaded = builder.Op(spv::Op::OpLoad, vec4, { color });
            const ID alpha = builder.Op(spv::Op::OpCompositeExtract, floatType, { loaded, 3 });
            const ID visible = builder.Op(spv::Op::OpFOrdGreaterThan, builder.TypeBool(), { alpha, builder.ConstantFloat(0.0f) });
            const ID write = builder.Reserve();
            const ID black = builder.Reserve();
            const ID merge = builder.Reserve();
            builder.OpVoid(spv::Op::OpSelectionMerge, { merge, 0 });
            builder.OpVoid(spv::Op::OpBranchConditional, { visible, write, black });
            builder.Block(write);
            builder.OpVoid(spv::Op::OpStore, { target, loaded });
            builder.OpVoid(spv::Op::OpBranch, { merge });
            builder.Block(black);
            const ID zero = builder.ConstantFloat(0.0f);
            builder.OpVoid(spv::Op::OpStore, { target, builder.ConstantComposite(vec4, std::array{ zero, zero, zero, zero }) });
            builder.OpVoid(spv::Op::OpBranch, { merge });
            builder.Block(merge);
            builder.OpVoid(spv::Op::OpReturn);
            builder.EndFunction();
            const std::array<ID, 2> interface = { color, target };
            builder.EntryPoint(spv::ExecutionModel::Fragment, main, "main", interface);
            builder.ExecutionMode(main, spv::ExecutionMode::OriginUpperLeft);
            return builder.Finish();
        }

        const TestCase Shaders("The SPIR-V builder makes valid vertex and fragment shaders", []
        {
            RUNNER_CHECK(IsValid(GetVertexShader(), "vertex"));
            RUNNER_CHECK(IsValid(GetFragmentShader(), "fragment"));
        });

        const TestCase Unique("Types and constants are made once each", []
        {
            SPIRVBuilder builder;
            const ID floatType = builder.TypeFloat();
            RUNNER_CHECK(builder.TypeFloat() == floatType);
            RUNNER_CHECK(builder.TypeVector(floatType, 4) == builder.TypeVector(floatType, 4));
            RUNNER_CHECK(builder.TypeVector(floatType, 4) != builder.TypeVector(floatType, 3));
            RUNNER_CHECK(builder.ConstantFloat(1.0f) == builder.ConstantFloat(1.0f));
            RUNNER_CHECK(builder.ConstantFloat(1.0f) != builder.ConstantUInt(0x3F800000));
            RUNNER_CHECK(builder.TypeInt(32, true) != builder.TypeInt(32, false));
            const std::array<ID, 1> members = { floatType };
            RUNNER_CHECK(builder.TypeStruct(members) != builder.TypeStruct(members));
        });
    }
}
