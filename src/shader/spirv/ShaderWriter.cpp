#include <runner/shader/spirv/ShaderWriter.hpp>

#include <algorithm>
#include <cassert>

namespace runner::shader
{
    /// Layout and operand helpers for typed shader instructions.
    namespace
    {
        /// The size of a vec4 of 32-bit components, the array stride of uniform block members.
        constexpr std::uint32_t Vec4Bytes = 16;

        /// An enumerator of the SPIR-V headers as an operand word.
        /// @tparam Enum The enumeration.
        /// @param value The enumerator.
        /// @return Its value.
        template <typename Enum>
        constexpr std::uint32_t Word(Enum value) noexcept
        {
            return static_cast<std::uint32_t>(value);
        }
    }

    ShaderWriter::ShaderWriter(spv::ExecutionModel executionModel) :
        model(executionModel)
    {
        builder.Capability(spv::Capability::Shader);
        const ID voidType = builder.TypeVoid();
        main = builder.BeginFunction(voidType, builder.TypeFunction(voidType));
    }

    ShaderWriter::ID ShaderWriter::Type(ScalarKind kind, std::uint32_t components)
    {
        ID scalar = 0;
        switch (kind)
        {
        case ScalarKind::Float:
            scalar = builder.TypeFloat();
            break;
        case ScalarKind::Int:
            scalar = builder.TypeInt(32, true);
            break;
        case ScalarKind::UInt:
            scalar = builder.TypeInt(32, false);
            break;
        case ScalarKind::Bool:
            scalar = builder.TypeBool();
            break;
        }
        return components == 1 ? scalar : builder.TypeVector(scalar, components);
    }

    ShaderWriter::ID ShaderWriter::PointerType(spv::StorageClass storage, ID pointee)
    {
        return builder.TypePointer(storage, pointee);
    }

    ShaderValue ShaderWriter::Constant(float number)
    {
        return Value(builder.ConstantFloat(number), ScalarKind::Float, 1);
    }

    ShaderValue ShaderWriter::Constant(std::initializer_list<float> numbers)
    {
        assert(numbers.size() >= 1 && numbers.size() <= 4);
        if (numbers.size() == 1)
        {
            return Constant(*numbers.begin());
        }
        std::vector<ID> parts;
        for (const float number : numbers)
        {
            parts.push_back(builder.ConstantFloat(number));
        }
        const auto count = static_cast<std::uint32_t>(numbers.size());
        return Value(builder.ConstantComposite(Type(ScalarKind::Float, count), parts), ScalarKind::Float, count);
    }

    ShaderValue ShaderWriter::ConstantInt(std::int32_t number)
    {
        return Value(builder.ConstantInt(number), ScalarKind::Int, 1);
    }

    ShaderValue ShaderWriter::ConstantUInt(std::uint32_t number)
    {
        return Value(builder.ConstantUInt(number), ScalarKind::UInt, 1);
    }

    ShaderValue ShaderWriter::ConstantBool(bool truth)
    {
        return Value(builder.ConstantBool(truth), ScalarKind::Bool, 1);
    }

    ShaderWriter::ID ShaderWriter::InterfaceVariable(spv::StorageClass storage, ScalarKind kind, std::uint32_t components)
    {
        const ID variable = builder.GlobalVariable(PointerType(storage, Type(kind, components)), storage);
        interface.push_back(variable);
        return variable;
    }

    ShaderWriter::ID ShaderWriter::Input(ScalarKind kind, std::uint32_t components, std::uint32_t location, bool flat)
    {
        const ID variable = InterfaceVariable(spv::StorageClass::Input, kind, components);
        builder.Decorate(variable, spv::Decoration::Location, { location });
        if (flat)
        {
            builder.Decorate(variable, spv::Decoration::Flat);
        }
        return variable;
    }

    ShaderWriter::ID ShaderWriter::Output(ScalarKind kind, std::uint32_t components, std::uint32_t location, bool flat)
    {
        const ID variable = InterfaceVariable(spv::StorageClass::Output, kind, components);
        builder.Decorate(variable, spv::Decoration::Location, { location });
        if (flat)
        {
            builder.Decorate(variable, spv::Decoration::Flat);
        }
        return variable;
    }

    ShaderWriter::ID ShaderWriter::BuiltInInput(spv::BuiltIn builtIn, ScalarKind kind, std::uint32_t components)
    {
        const ID variable = InterfaceVariable(spv::StorageClass::Input, kind, components);
        builder.Decorate(variable, spv::Decoration::BuiltIn, { Word(builtIn) });
        return variable;
    }

    ShaderWriter::ID ShaderWriter::BuiltInOutput(spv::BuiltIn builtIn, ScalarKind kind, std::uint32_t components)
    {
        const ID variable = InterfaceVariable(spv::StorageClass::Output, kind, components);
        builder.Decorate(variable, spv::Decoration::BuiltIn, { Word(builtIn) });
        replacesDepth |= builtIn == spv::BuiltIn::FragDepth;
        return variable;
    }

    ShaderWriter::ID ShaderWriter::UniformBlock(std::uint32_t set, std::uint32_t binding, std::span<const std::uint32_t> vec4ArrayLengths, std::string_view name)
    {
        return UniformBlock(set, binding, vec4ArrayLengths, {}, name);
    }

    ShaderWriter::ID ShaderWriter::UniformBlock(std::uint32_t set, std::uint32_t binding, std::span<const std::uint32_t> vec4ArrayLengths, std::span<const ScalarKind> kinds, std::string_view name)
    {
        std::vector<ID> members;
        for (std::size_t i = 0; i < vec4ArrayLengths.size(); i++)
        {
            const std::uint32_t length = vec4ArrayLengths[i];
            const ID vec4 = Type(i < kinds.size() ? kinds[i] : ScalarKind::Float, 4);
            // Arrays of one type and length are one type, whose stride is decorated once.
            const ID array = builder.TypeArray(vec4, builder.ConstantUInt(length));
            if (std::ranges::find(stridedArrays, array) == stridedArrays.end())
            {
                builder.Decorate(array, spv::Decoration::ArrayStride, { Vec4Bytes });
                stridedArrays.push_back(array);
            }
            members.push_back(array);
        }
        const ID structure = builder.TypeStruct(members);
        builder.Decorate(structure, spv::Decoration::Block);
        std::uint32_t offset = 0;
        for (std::uint32_t i = 0; i < vec4ArrayLengths.size(); i++)
        {
            builder.DecorateMember(structure, i, spv::Decoration::Offset, { offset });
            offset += vec4ArrayLengths[i] * Vec4Bytes;
        }
        const ID variable = builder.GlobalVariable(PointerType(spv::StorageClass::Uniform, structure), spv::StorageClass::Uniform);
        builder.Decorate(variable, spv::Decoration::DescriptorSet, { set });
        builder.Decorate(variable, spv::Decoration::Binding, { binding });
        builder.Name(variable, name);
        if (!kinds.empty())
        {
            blockKinds.emplace_back(variable, std::vector<ScalarKind>(kinds.begin(), kinds.end()));
        }
        return variable;
    }

    ShaderValue ShaderWriter::Member(ID block, std::uint32_t memberIndex, ShaderValue index)
    {
        ScalarKind kind = ScalarKind::Float;
        for (const auto& [variable, kinds] : blockKinds)
        {
            if (variable == block && memberIndex < kinds.size())
            {
                kind = kinds[memberIndex];
            }
        }
        const ID vec4 = Type(kind, 4);
        const ID pointer = builder.Op(spv::Op::OpAccessChain, PointerType(spv::StorageClass::Uniform, vec4), { block, builder.ConstantInt(static_cast<std::int32_t>(memberIndex)), index.ID });
        return Value(builder.Op(spv::Op::OpLoad, vec4, { pointer }), kind, 4);
    }

    ShaderValue ShaderWriter::Member(ID block, std::uint32_t memberIndex, std::uint32_t index)
    {
        return Member(block, memberIndex, ConstantInt(static_cast<std::int32_t>(index)));
    }

    ShaderWriter::ID ShaderWriter::Sampler(std::uint32_t set, std::uint32_t binding, spv::Dim dimension)
    {
        const ID image = builder.TypeImage(builder.TypeFloat(), dimension, false, false, false, 1, spv::ImageFormat::Unknown);
        const ID sampled = builder.TypeSampledImage(image);
        const ID variable = builder.GlobalVariable(PointerType(spv::StorageClass::UniformConstant, sampled), spv::StorageClass::UniformConstant);
        builder.Decorate(variable, spv::Decoration::DescriptorSet, { set });
        builder.Decorate(variable, spv::Decoration::Binding, { binding });
        return variable;
    }

    ShaderValue ShaderWriter::Sample(ID samplerVariable, spv::Dim dimension, ShaderValue coordinates)
    {
        const ID image = builder.TypeImage(builder.TypeFloat(), dimension, false, false, false, 1, spv::ImageFormat::Unknown);
        const ID sampled = builder.TypeSampledImage(image);
        const ID loaded = builder.Op(spv::Op::OpLoad, sampled, { samplerVariable });
        const ID vec4 = Type(ScalarKind::Float, 4);
        return Value(builder.Op(spv::Op::OpImageSampleImplicitLod, vec4, { loaded, coordinates.ID }), ScalarKind::Float, 4);
    }

    ShaderValue ShaderWriter::SampleProjected(ID samplerVariable, ShaderValue coordinates)
    {
        const spv::Dim dimension = coordinates.Components == 3 ? spv::Dim::Dim2D : spv::Dim::Dim3D;
        const ID image = builder.TypeImage(builder.TypeFloat(), dimension, false, false, false, 1, spv::ImageFormat::Unknown);
        const ID sampled = builder.TypeSampledImage(image);
        const ID loaded = builder.Op(spv::Op::OpLoad, sampled, { samplerVariable });
        const ID vec4 = Type(ScalarKind::Float, 4);
        return Value(builder.Op(spv::Op::OpImageSampleProjImplicitLod, vec4, { loaded, coordinates.ID }), ScalarKind::Float, 4);
    }

    ShaderValue ShaderWriter::SampleLevel(ID samplerVariable, spv::Dim dimension, ShaderValue coordinates, float level)
    {
        return SampleLevel(samplerVariable, dimension, coordinates, Constant(level));
    }

    ShaderValue ShaderWriter::SampleLevel(ID samplerVariable, spv::Dim dimension, ShaderValue coordinates, ShaderValue level)
    {
        const ID image = builder.TypeImage(builder.TypeFloat(), dimension, false, false, false, 1, spv::ImageFormat::Unknown);
        const ID sampled = builder.TypeSampledImage(image);
        const ID loaded = builder.Op(spv::Op::OpLoad, sampled, { samplerVariable });
        const ID vec4 = Type(ScalarKind::Float, 4);
        return Value(builder.Op(spv::Op::OpImageSampleExplicitLod, vec4, { loaded, coordinates.ID, Word(spv::ImageOperandsMask::Lod), level.ID }), ScalarKind::Float, 4);
    }

    ShaderValue ShaderWriter::Fetch(ID samplerVariable, ShaderValue texel)
    {
        const ID image = builder.TypeImage(builder.TypeFloat(), spv::Dim::Dim2D, false, false, false, 1, spv::ImageFormat::Unknown);
        const ID loaded = builder.Op(spv::Op::OpLoad, builder.TypeSampledImage(image), { samplerVariable });
        const ID bare = builder.Op(spv::Op::OpImage, image, { loaded });
        const ID vec4 = Type(ScalarKind::Float, 4);
        return Value(builder.Op(spv::Op::OpImageFetch, vec4, { bare, texel.ID, Word(spv::ImageOperandsMask::Lod), ConstantInt(0).ID }), ScalarKind::Float, 4);
    }

    ShaderValue ShaderWriter::QuerySize(ID samplerVariable)
    {
        builder.Capability(spv::Capability::ImageQuery);
        const ID image = builder.TypeImage(builder.TypeFloat(), spv::Dim::Dim2D, false, false, false, 1, spv::ImageFormat::Unknown);
        const ID loaded = builder.Op(spv::Op::OpLoad, builder.TypeSampledImage(image), { samplerVariable });
        const ID bare = builder.Op(spv::Op::OpImage, image, { loaded });
        return Value(builder.Op(spv::Op::OpImageQuerySizeLod, Type(ScalarKind::Int, 2), { bare, ConstantInt(0).ID }), ScalarKind::Int, 2);
    }

    ShaderWriter::ID ShaderWriter::Variable(ScalarKind kind, std::uint32_t components, ShaderValue initial)
    {
        const ID pointer = builder.FunctionVariable(PointerType(spv::StorageClass::Function, Type(kind, components)));
        Store(pointer, initial);
        return pointer;
    }

    ShaderWriter::ID ShaderWriter::ArrayVariable(std::uint32_t count, ShaderValue initial)
    {
        const ID vec4 = Type(ScalarKind::Float, 4);
        const ID arrayType = builder.TypeArray(vec4, builder.ConstantUInt(count));
        const ID pointer = builder.FunctionVariable(PointerType(spv::StorageClass::Function, arrayType));
        const std::vector<std::uint32_t> elements(count, initial.ID);
        builder.OpVoid(spv::Op::OpStore, { pointer, builder.Op(spv::Op::OpCompositeConstruct, arrayType, elements) });
        return pointer;
    }

    ShaderWriter::ID ShaderWriter::Element(ID array, ShaderValue index)
    {
        return builder.Op(spv::Op::OpAccessChain, PointerType(spv::StorageClass::Function, Type(ScalarKind::Float, 4)), { array, index.ID });
    }

    ShaderValue ShaderWriter::Load(ID pointer, ScalarKind kind, std::uint32_t components)
    {
        return Value(builder.Op(spv::Op::OpLoad, Type(kind, components), { pointer }), kind, components);
    }

    void ShaderWriter::Store(ID pointer, ShaderValue stored)
    {
        builder.OpVoid(spv::Op::OpStore, { pointer, stored.ID });
    }

    void ShaderWriter::StoreMasked(ID pointer, ShaderValue stored, std::uint32_t mask)
    {
        mask &= 0xF;
        if (mask == 0)
        {
            return;
        }
        stored = Resize(stored, 4);
        if (mask == 0xF)
        {
            Store(pointer, stored);
            return;
        }
        const ShaderValue old = Load(pointer, ScalarKind::Float, 4);
        std::array<std::uint32_t, 6> operands{ stored.ID, old.ID };
        for (std::uint32_t i = 0; i < 4; i++)
        {
            operands[2 + i] = (mask >> (3 - i) & 1) ? i : 4 + i;
        }
        Store(pointer, Value(builder.Op(spv::Op::OpVectorShuffle, Type(ScalarKind::Float, 4), operands), ScalarKind::Float, 4));
    }

    ShaderValue ShaderWriter::ComponentAt(ShaderValue source, ShaderValue index)
    {
        if (source.Components == 1)
        {
            return source;
        }
        return Value(builder.Op(spv::Op::OpVectorExtractDynamic, Type(source.Kind, 1), { source.ID, index.ID }), source.Kind, 1);
    }

    ShaderValue ShaderWriter::Swizzle(ShaderValue source, std::span<const std::uint32_t> components)
    {
        const auto count = static_cast<std::uint32_t>(components.size());
        if (source.Components == 1)
        {
            return Splat(source, count);
        }
        if (count == 1)
        {
            return Component(source, components[0]);
        }
        std::vector<std::uint32_t> operands{ source.ID, source.ID };
        operands.insert(operands.end(), components.begin(), components.end());
        return Value(builder.Op(spv::Op::OpVectorShuffle, Type(source.Kind, count), operands), source.Kind, count);
    }

    ShaderValue ShaderWriter::Swizzle(ShaderValue source, std::initializer_list<std::uint32_t> components)
    {
        return Swizzle(source, std::span<const std::uint32_t>(components.begin(), components.size()));
    }

    ShaderValue ShaderWriter::Component(ShaderValue source, std::uint32_t index)
    {
        if (source.Components == 1)
        {
            return source;
        }
        return Value(builder.Op(spv::Op::OpCompositeExtract, Type(source.Kind, 1), { source.ID, index }), source.Kind, 1);
    }

    ShaderValue ShaderWriter::Splat(ShaderValue scalar, std::uint32_t components)
    {
        if (components == 1)
        {
            return scalar;
        }
        std::vector<std::uint32_t> operands(components, scalar.ID);
        return Value(builder.Op(spv::Op::OpCompositeConstruct, Type(scalar.Kind, components), operands), scalar.Kind, components);
    }

    ShaderValue ShaderWriter::Compose(std::span<const ShaderValue> parts)
    {
        std::uint32_t count = 0;
        std::vector<std::uint32_t> operands;
        for (const ShaderValue& part : parts)
        {
            count += part.Components;
            operands.push_back(part.ID);
        }
        assert(count >= 2 && count <= 4);
        return Value(builder.Op(spv::Op::OpCompositeConstruct, Type(parts[0].Kind, count), operands), parts[0].Kind, count);
    }

    ShaderValue ShaderWriter::Compose(std::initializer_list<ShaderValue> parts)
    {
        return Compose(std::span<const ShaderValue>(parts.begin(), parts.size()));
    }

    ShaderValue ShaderWriter::Resize(ShaderValue source, std::uint32_t components)
    {
        if (source.Components == components)
        {
            return source;
        }
        if (source.Components == 1)
        {
            return Splat(source, components);
        }
        if (source.Components > components)
        {
            static constexpr std::array<std::uint32_t, 4> First = { 0, 1, 2, 3 };
            return Swizzle(source, std::span(First.data(), components));
        }
        std::vector<ShaderValue> parts{ source };
        const ShaderValue zero = source.Kind == ScalarKind::Float ? Constant(0.0f) : ConstantInt(0);
        for (std::uint32_t i = source.Components; i < components; i++)
        {
            parts.push_back(zero);
        }
        return Compose(parts);
    }

    std::pair<ShaderValue, ShaderValue> ShaderWriter::Match(ShaderValue a, ShaderValue b)
    {
        const std::uint32_t count = std::max(a.Components, b.Components);
        return { Resize(a, count), Resize(b, count) };
    }

    ShaderValue ShaderWriter::Binary(spv::Op opcode, ShaderValue a, ShaderValue b)
    {
        const auto [left, right] = Match(a, b);
        return Value(builder.Op(opcode, Type(left.Kind, left.Components), { left.ID, right.ID }), left.Kind, left.Components);
    }

    ShaderValue ShaderWriter::Add(ShaderValue a, ShaderValue b)
    {
        return Binary(a.Kind == ScalarKind::Float ? spv::Op::OpFAdd : spv::Op::OpIAdd, a, b);
    }

    ShaderValue ShaderWriter::Subtract(ShaderValue a, ShaderValue b)
    {
        return Binary(a.Kind == ScalarKind::Float ? spv::Op::OpFSub : spv::Op::OpISub, a, b);
    }

    ShaderValue ShaderWriter::Multiply(ShaderValue a, ShaderValue b)
    {
        return Binary(a.Kind == ScalarKind::Float ? spv::Op::OpFMul : spv::Op::OpIMul, a, b);
    }

    ShaderValue ShaderWriter::Divide(ShaderValue a, ShaderValue b)
    {
        return Binary(spv::Op::OpFDiv, a, b);
    }

    ShaderValue ShaderWriter::Negate(ShaderValue a)
    {
        return Value(builder.Op(spv::Op::OpFNegate, Type(a.Kind, a.Components), { a.ID }), a.Kind, a.Components);
    }

    ShaderValue ShaderWriter::Dot(ShaderValue a, ShaderValue b)
    {
        const auto [left, right] = Match(a, b);
        if (left.Components == 1)
        {
            return Multiply(left, right);
        }
        return Value(builder.Op(spv::Op::OpDot, Type(ScalarKind::Float, 1), { left.ID, right.ID }), ScalarKind::Float, 1);
    }

    ShaderValue ShaderWriter::Minimum(ShaderValue a, ShaderValue b)
    {
        const auto [left, right] = Match(a, b);
        return Value(builder.GLSL(Type(ScalarKind::Float, left.Components), GLSLstd450FMin, { left.ID, right.ID }), ScalarKind::Float, left.Components);
    }

    ShaderValue ShaderWriter::Maximum(ShaderValue a, ShaderValue b)
    {
        const auto [left, right] = Match(a, b);
        return Value(builder.GLSL(Type(ScalarKind::Float, left.Components), GLSLstd450FMax, { left.ID, right.ID }), ScalarKind::Float, left.Components);
    }

    ShaderValue ShaderWriter::Power(ShaderValue a, ShaderValue b)
    {
        const auto [left, right] = Match(a, b);
        return Value(builder.GLSL(Type(ScalarKind::Float, left.Components), GLSLstd450Pow, { left.ID, right.ID }), ScalarKind::Float, left.Components);
    }

    ShaderValue ShaderWriter::Clamp(ShaderValue source, float low, float high)
    {
        const ShaderValue lowValue = Splat(Constant(low), source.Components);
        const ShaderValue highValue = Splat(Constant(high), source.Components);
        return Value(builder.GLSL(Type(ScalarKind::Float, source.Components), GLSLstd450FClamp, { source.ID, lowValue.ID, highValue.ID }), ScalarKind::Float, source.Components);
    }

    ShaderValue ShaderWriter::Mix(ShaderValue a, ShaderValue b, ShaderValue weight)
    {
        const std::uint32_t count = std::max({ a.Components, b.Components, weight.Components });
        a = Resize(a, count);
        b = Resize(b, count);
        weight = Resize(weight, count);
        return Value(builder.GLSL(Type(ScalarKind::Float, count), GLSLstd450FMix, { a.ID, b.ID, weight.ID }), ScalarKind::Float, count);
    }

    ShaderValue ShaderWriter::Extended(GLSLstd450 instruction, ShaderValue source)
    {
        return Value(builder.GLSL(Type(source.Kind, source.Components), instruction, { source.ID }), source.Kind, source.Components);
    }

    ShaderValue ShaderWriter::SquareRoot(ShaderValue source)
    {
        return Extended(GLSLstd450Sqrt, source);
    }

    ShaderValue ShaderWriter::Round(ShaderValue source)
    {
        return Extended(GLSLstd450Round, source);
    }

    ShaderValue ShaderWriter::Sign(ShaderValue source)
    {
        return Extended(GLSLstd450FSign, source);
    }

    ShaderValue ShaderWriter::SmoothStep(ShaderValue low, ShaderValue high, ShaderValue source)
    {
        const std::uint32_t count = source.Components;
        return Value(builder.GLSL(Type(ScalarKind::Float, count), GLSLstd450SmoothStep, { Resize(low, count).ID, Resize(high, count).ID, source.ID }), ScalarKind::Float, count);
    }

    ShaderValue ShaderWriter::DerivativeX(ShaderValue source)
    {
        return Value(builder.Op(spv::Op::OpDPdx, Type(ScalarKind::Float, source.Components), { source.ID }), ScalarKind::Float, source.Components);
    }

    ShaderValue ShaderWriter::DerivativeY(ShaderValue source)
    {
        return Value(builder.Op(spv::Op::OpDPdy, Type(ScalarKind::Float, source.Components), { source.ID }), ScalarKind::Float, source.Components);
    }

    ShaderValue ShaderWriter::Floor(ShaderValue source)
    {
        return Extended(GLSLstd450Floor, source);
    }

    ShaderValue ShaderWriter::Absolute(ShaderValue source)
    {
        return Extended(GLSLstd450FAbs, source);
    }

    ShaderValue ShaderWriter::Exp2(ShaderValue source)
    {
        return Extended(GLSLstd450Exp2, source);
    }

    ShaderValue ShaderWriter::Log2(ShaderValue source)
    {
        return Extended(GLSLstd450Log2, source);
    }

    ShaderValue ShaderWriter::Compare(spv::Op opcode, ShaderValue a, ShaderValue b)
    {
        const auto [left, right] = Match(a, b);
        return Value(builder.Op(opcode, Type(ScalarKind::Bool, left.Components), { left.ID, right.ID }), ScalarKind::Bool, left.Components);
    }

    ShaderValue ShaderWriter::LogicalAnd(ShaderValue a, ShaderValue b)
    {
        return Binary(spv::Op::OpLogicalAnd, a, b);
    }

    ShaderValue ShaderWriter::LogicalOr(ShaderValue a, ShaderValue b)
    {
        return Binary(spv::Op::OpLogicalOr, a, b);
    }

    ShaderValue ShaderWriter::LogicalNot(ShaderValue a)
    {
        return Value(builder.Op(spv::Op::OpLogicalNot, Type(ScalarKind::Bool, a.Components), { a.ID }), ScalarKind::Bool, a.Components);
    }

    ShaderValue ShaderWriter::IsNaN(ShaderValue source)
    {
        return Value(builder.Op(spv::Op::OpIsNan, Type(ScalarKind::Bool, source.Components), { source.ID }), ScalarKind::Bool, source.Components);
    }

    ShaderValue ShaderWriter::IsInfinite(ShaderValue source)
    {
        return Value(builder.Op(spv::Op::OpIsInf, Type(ScalarKind::Bool, source.Components), { source.ID }), ScalarKind::Bool, source.Components);
    }

    ShaderValue ShaderWriter::Select(ShaderValue condition, ShaderValue whenTrue, ShaderValue whenFalse)
    {
        auto [left, right] = Match(whenTrue, whenFalse);
        // Before SPIR-V 1.4 a vector is chosen with a condition of as many components.
        condition = Resize(condition, left.Components);
        return Value(builder.Op(spv::Op::OpSelect, Type(left.Kind, left.Components), { condition.ID, left.ID, right.ID }), left.Kind, left.Components);
    }

    ShaderValue ShaderWriter::ToFloat(ShaderValue condition)
    {
        return Select(condition, Splat(Constant(1.0f), condition.Components), Splat(Constant(0.0f), condition.Components));
    }

    ShaderValue ShaderWriter::ConvertToInt(ShaderValue source)
    {
        return Value(builder.Op(spv::Op::OpConvertFToS, Type(ScalarKind::Int, source.Components), { source.ID }), ScalarKind::Int, source.Components);
    }

    ShaderValue ShaderWriter::ConvertToFloat(ShaderValue source)
    {
        const spv::Op opcode = source.Kind == ScalarKind::UInt ? spv::Op::OpConvertUToF : spv::Op::OpConvertSToF;
        return Value(builder.Op(opcode, Type(ScalarKind::Float, source.Components), { source.ID }), ScalarKind::Float, source.Components);
    }

    ShaderValue ShaderWriter::Bitcast(ShaderValue source, ScalarKind kind)
    {
        return Value(builder.Op(spv::Op::OpBitcast, Type(kind, source.Components), { source.ID }), kind, source.Components);
    }

    ShaderValue ShaderWriter::Integer(spv::Op opcode, ShaderValue a, ShaderValue b)
    {
        return Binary(opcode, a, b);
    }

    ShaderValue ShaderWriter::Bits(ShaderValue source, std::uint32_t bit, std::uint32_t length)
    {
        return Bits(source, ConstantUInt(bit), length);
    }

    ShaderValue ShaderWriter::Bits(ShaderValue source, ShaderValue bit, std::uint32_t length)
    {
        const ShaderValue count = source.Kind == ScalarKind::Int ? ConstantInt(static_cast<std::int32_t>(length)) : ConstantUInt(length);
        const spv::Op opcode = source.Kind == ScalarKind::Int ? spv::Op::OpBitFieldSExtract : spv::Op::OpBitFieldUExtract;
        return Value(builder.Op(opcode, Type(source.Kind, source.Components), { source.ID, bit.ID, count.ID }), source.Kind, source.Components);
    }

    ShaderValue ShaderWriter::BitSet(ShaderValue source, std::uint32_t bit)
    {
        const ShaderValue one = source.Kind == ScalarKind::Int ? ConstantInt(1) : ConstantUInt(1);
        return Compare(spv::Op::OpIEqual, Bits(source, bit, 1), one);
    }

    ShaderValue ShaderWriter::Equals(ShaderValue source, std::uint32_t number)
    {
        const ShaderValue other = source.Kind == ScalarKind::Int ? ConstantInt(static_cast<std::int32_t>(number)) : ConstantUInt(number);
        return Compare(spv::Op::OpIEqual, source, other);
    }

    ShaderWriter::ID ShaderWriter::BeginSelection(ShaderValue condition, ID body)
    {
        const ID merge = builder.Reserve();
        builder.OpVoid(spv::Op::OpSelectionMerge, { merge, Word(spv::SelectionControlMask::MaskNone) });
        builder.OpVoid(spv::Op::OpBranchConditional, { condition.ID, body, merge });
        return merge;
    }

    void ShaderWriter::EndSelection(ID merge)
    {
        builder.OpVoid(spv::Op::OpBranch, { merge });
        builder.Block(merge);
    }

    ShaderWriter::LoopBlocks ShaderWriter::BeginLoop(ID counter, ShaderValue count)
    {
        const LoopBlocks blocks{ builder.Reserve(), builder.Reserve(), builder.Reserve() };
        const ID body = builder.Reserve();
        builder.OpVoid(spv::Op::OpBranch, { blocks.Header });
        builder.Block(blocks.Header);
        const ShaderValue running = Compare(spv::Op::OpSLessThan, Load(counter, ScalarKind::Int, 1), count);
        builder.OpVoid(spv::Op::OpLoopMerge, { blocks.Merge, blocks.Continue, Word(spv::LoopControlMask::MaskNone) });
        builder.OpVoid(spv::Op::OpBranchConditional, { running.ID, body, blocks.Merge });
        builder.Block(body);
        return blocks;
    }

    void ShaderWriter::EndLoop(const LoopBlocks& blocks, ID counter)
    {
        builder.OpVoid(spv::Op::OpBranch, { blocks.Continue });
        builder.Block(blocks.Continue);
        Store(counter, Add(Load(counter, ScalarKind::Int, 1), ConstantInt(1)));
        builder.OpVoid(spv::Op::OpBranch, { blocks.Header });
        builder.Block(blocks.Merge);
    }

    void ShaderWriter::DiscardIf(ShaderValue condition)
    {
        const ID kill = builder.Reserve();
        const ID merge = builder.Reserve();
        builder.OpVoid(spv::Op::OpSelectionMerge, { merge, Word(spv::SelectionControlMask::MaskNone) });
        builder.OpVoid(spv::Op::OpBranchConditional, { condition.ID, kill, merge });
        builder.Block(kill);
        builder.OpVoid(spv::Op::OpKill);
        builder.Block(merge);
    }

    std::vector<std::uint32_t> ShaderWriter::Finish()
    {
        builder.OpVoid(spv::Op::OpReturn);
        builder.EndFunction();
        builder.EntryPoint(model, main, "main", interface);
        if (model == spv::ExecutionModel::Fragment)
        {
            builder.ExecutionMode(main, spv::ExecutionMode::OriginUpperLeft);
            if (replacesDepth)
            {
                builder.ExecutionMode(main, spv::ExecutionMode::DepthReplacing);
            }
        }
        return builder.Finish();
    }
}
