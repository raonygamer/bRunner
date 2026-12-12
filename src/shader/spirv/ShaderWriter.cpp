#include <runner/shader/spirv/ShaderWriter.hpp>

#include <algorithm>
#include <cassert>

namespace runner::shader
{
    namespace
    {
        constexpr std::uint32_t Vec4Bytes = 16;

        template <typename Enum>
        constexpr std::uint32_t word(Enum value) noexcept
        {
            return static_cast<std::uint32_t>(value);
        }
    }

    ShaderWriter::ShaderWriter(spv::ExecutionModel model) :
        m_Model(model)
    {
        m_Builder.capability(spv::Capability::Shader);
        const ID voidType = m_Builder.typeVoid();
        m_Main = m_Builder.beginFunction(voidType, m_Builder.typeFunction(voidType));
    }

    ShaderWriter::ID ShaderWriter::type(ScalarKind kind, std::uint32_t components)
    {
        ID scalar = 0;
        switch (kind)
        {
        case ScalarKind::Float:
            scalar = m_Builder.typeFloat();
            break;
        case ScalarKind::Int:
            scalar = m_Builder.typeInt(32, true);
            break;
        case ScalarKind::UInt:
            scalar = m_Builder.typeInt(32, false);
            break;
        case ScalarKind::Bool:
            scalar = m_Builder.typeBool();
            break;
        }
        return components == 1 ? scalar : m_Builder.typeVector(scalar, components);
    }

    ShaderWriter::ID ShaderWriter::pointerType(spv::StorageClass storage, ID pointee)
    {
        return m_Builder.typePointer(storage, pointee);
    }

    ShaderValue ShaderWriter::constant(float number)
    {
        return value(m_Builder.constantFloat(number), ScalarKind::Float, 1);
    }

    ShaderValue ShaderWriter::constant(std::initializer_list<float> numbers)
    {
        assert(numbers.size() >= 1 && numbers.size() <= 4);
        if (numbers.size() == 1)
        {
            return constant(*numbers.begin());
        }
        std::vector<ID> parts;
        for (const float number : numbers)
        {
            parts.push_back(m_Builder.constantFloat(number));
        }
        const auto count = static_cast<std::uint32_t>(numbers.size());
        return value(m_Builder.constantComposite(type(ScalarKind::Float, count), parts), ScalarKind::Float, count);
    }

    ShaderValue ShaderWriter::constantInt(std::int32_t number)
    {
        return value(m_Builder.constantInt(number), ScalarKind::Int, 1);
    }

    ShaderValue ShaderWriter::constantUInt(std::uint32_t number)
    {
        return value(m_Builder.constantUInt(number), ScalarKind::UInt, 1);
    }

    ShaderValue ShaderWriter::constantBool(bool truth)
    {
        return value(m_Builder.constantBool(truth), ScalarKind::Bool, 1);
    }

    ShaderWriter::ID ShaderWriter::interfaceVariable(spv::StorageClass storage, ScalarKind kind, std::uint32_t components)
    {
        const ID variable = m_Builder.globalVariable(pointerType(storage, type(kind, components)), storage);
        m_Interface.push_back(variable);
        return variable;
    }

    ShaderWriter::ID ShaderWriter::input(ScalarKind kind, std::uint32_t components, std::uint32_t location, bool flat)
    {
        const ID variable = interfaceVariable(spv::StorageClass::Input, kind, components);
        m_Builder.decorate(variable, spv::Decoration::Location, { location });
        if (flat)
        {
            m_Builder.decorate(variable, spv::Decoration::Flat);
        }
        return variable;
    }

    ShaderWriter::ID ShaderWriter::output(ScalarKind kind, std::uint32_t components, std::uint32_t location, bool flat)
    {
        const ID variable = interfaceVariable(spv::StorageClass::Output, kind, components);
        m_Builder.decorate(variable, spv::Decoration::Location, { location });
        if (flat)
        {
            m_Builder.decorate(variable, spv::Decoration::Flat);
        }
        return variable;
    }

    ShaderWriter::ID ShaderWriter::builtInInput(spv::BuiltIn builtIn, ScalarKind kind, std::uint32_t components)
    {
        const ID variable = interfaceVariable(spv::StorageClass::Input, kind, components);
        m_Builder.decorate(variable, spv::Decoration::BuiltIn, { word(builtIn) });
        return variable;
    }

    ShaderWriter::ID ShaderWriter::builtInOutput(spv::BuiltIn builtIn, ScalarKind kind, std::uint32_t components)
    {
        const ID variable = interfaceVariable(spv::StorageClass::Output, kind, components);
        m_Builder.decorate(variable, spv::Decoration::BuiltIn, { word(builtIn) });
        m_ReplacesDepth |= builtIn == spv::BuiltIn::FragDepth;
        return variable;
    }

    ShaderWriter::ID ShaderWriter::uniformBlock(std::uint32_t set, std::uint32_t binding, std::span<const std::uint32_t> vec4ArrayLengths, std::string_view name)
    {
        return uniformBlock(set, binding, vec4ArrayLengths, {}, name);
    }

    ShaderWriter::ID ShaderWriter::uniformBlock(std::uint32_t set, std::uint32_t binding, std::span<const std::uint32_t> vec4ArrayLengths, std::span<const ScalarKind> kinds, std::string_view name)
    {
        std::vector<ID> members;
        for (std::size_t i = 0; i < vec4ArrayLengths.size(); i++)
        {
            const std::uint32_t length = vec4ArrayLengths[i];
            const ID vec4 = type(i < kinds.size() ? kinds[i] : ScalarKind::Float, 4);
            // Arrays of one type and length are one type, whose stride is decorated once.
            const ID array = m_Builder.typeArray(vec4, m_Builder.constantUInt(length));
            if (std::ranges::find(m_StridedArrays, array) == m_StridedArrays.end())
            {
                m_Builder.decorate(array, spv::Decoration::ArrayStride, { Vec4Bytes });
                m_StridedArrays.push_back(array);
            }
            members.push_back(array);
        }
        const ID structure = m_Builder.typeStruct(members);
        m_Builder.decorate(structure, spv::Decoration::Block);
        std::uint32_t offset = 0;
        for (std::uint32_t i = 0; i < vec4ArrayLengths.size(); i++)
        {
            m_Builder.decorateMember(structure, i, spv::Decoration::Offset, { offset });
            offset += vec4ArrayLengths[i] * Vec4Bytes;
        }
        const ID variable = m_Builder.globalVariable(pointerType(spv::StorageClass::Uniform, structure), spv::StorageClass::Uniform);
        m_Builder.decorate(variable, spv::Decoration::DescriptorSet, { set });
        m_Builder.decorate(variable, spv::Decoration::Binding, { binding });
        m_Builder.name(variable, name);
        if (!kinds.empty())
        {
            m_BlockKinds.emplace_back(variable, std::vector<ScalarKind>(kinds.begin(), kinds.end()));
        }
        return variable;
    }

    ShaderValue ShaderWriter::member(ID block, std::uint32_t memberIndex, ShaderValue index)
    {
        ScalarKind kind = ScalarKind::Float;
        for (const auto& [variable, kinds] : m_BlockKinds)
        {
            if (variable == block && memberIndex < kinds.size())
            {
                kind = kinds[memberIndex];
            }
        }
        const ID vec4 = type(kind, 4);
        const ID pointer = m_Builder.op(spv::Op::OpAccessChain, pointerType(spv::StorageClass::Uniform, vec4), { block, m_Builder.constantInt(static_cast<std::int32_t>(memberIndex)), index.ID });
        return value(m_Builder.op(spv::Op::OpLoad, vec4, { pointer }), kind, 4);
    }

    ShaderValue ShaderWriter::member(ID block, std::uint32_t memberIndex, std::uint32_t index)
    {
        return member(block, memberIndex, constantInt(static_cast<std::int32_t>(index)));
    }

    ShaderWriter::ID ShaderWriter::sampler(std::uint32_t set, std::uint32_t binding, spv::Dim dimension)
    {
        const ID image = m_Builder.typeImage(m_Builder.typeFloat(), dimension, false, false, false, 1, spv::ImageFormat::Unknown);
        const ID sampled = m_Builder.typeSampledImage(image);
        const ID variable = m_Builder.globalVariable(pointerType(spv::StorageClass::UniformConstant, sampled), spv::StorageClass::UniformConstant);
        m_Builder.decorate(variable, spv::Decoration::DescriptorSet, { set });
        m_Builder.decorate(variable, spv::Decoration::Binding, { binding });
        return variable;
    }

    ShaderValue ShaderWriter::sample(ID samplerVariable, spv::Dim dimension, ShaderValue coordinates)
    {
        const ID image = m_Builder.typeImage(m_Builder.typeFloat(), dimension, false, false, false, 1, spv::ImageFormat::Unknown);
        const ID sampled = m_Builder.typeSampledImage(image);
        const ID loaded = m_Builder.op(spv::Op::OpLoad, sampled, { samplerVariable });
        const ID vec4 = type(ScalarKind::Float, 4);
        return value(m_Builder.op(spv::Op::OpImageSampleImplicitLod, vec4, { loaded, coordinates.ID }), ScalarKind::Float, 4);
    }

    ShaderValue ShaderWriter::sampleProjected(ID samplerVariable, ShaderValue coordinates)
    {
        const spv::Dim dimension = coordinates.Components == 3 ? spv::Dim::Dim2D : spv::Dim::Dim3D;
        const ID image = m_Builder.typeImage(m_Builder.typeFloat(), dimension, false, false, false, 1, spv::ImageFormat::Unknown);
        const ID sampled = m_Builder.typeSampledImage(image);
        const ID loaded = m_Builder.op(spv::Op::OpLoad, sampled, { samplerVariable });
        const ID vec4 = type(ScalarKind::Float, 4);
        return value(m_Builder.op(spv::Op::OpImageSampleProjImplicitLod, vec4, { loaded, coordinates.ID }), ScalarKind::Float, 4);
    }

    ShaderValue ShaderWriter::sampleLevel(ID samplerVariable, spv::Dim dimension, ShaderValue coordinates, float level)
    {
        return sampleLevel(samplerVariable, dimension, coordinates, constant(level));
    }

    ShaderValue ShaderWriter::sampleLevel(ID samplerVariable, spv::Dim dimension, ShaderValue coordinates, ShaderValue level)
    {
        const ID image = m_Builder.typeImage(m_Builder.typeFloat(), dimension, false, false, false, 1, spv::ImageFormat::Unknown);
        const ID sampled = m_Builder.typeSampledImage(image);
        const ID loaded = m_Builder.op(spv::Op::OpLoad, sampled, { samplerVariable });
        const ID vec4 = type(ScalarKind::Float, 4);
        return value(m_Builder.op(spv::Op::OpImageSampleExplicitLod, vec4, { loaded, coordinates.ID, word(spv::ImageOperandsMask::Lod), level.ID }), ScalarKind::Float, 4);
    }

    ShaderValue ShaderWriter::fetch(ID samplerVariable, ShaderValue texel)
    {
        const ID image = m_Builder.typeImage(m_Builder.typeFloat(), spv::Dim::Dim2D, false, false, false, 1, spv::ImageFormat::Unknown);
        const ID loaded = m_Builder.op(spv::Op::OpLoad, m_Builder.typeSampledImage(image), { samplerVariable });
        const ID bare = m_Builder.op(spv::Op::OpImage, image, { loaded });
        const ID vec4 = type(ScalarKind::Float, 4);
        return value(m_Builder.op(spv::Op::OpImageFetch, vec4, { bare, texel.ID, word(spv::ImageOperandsMask::Lod), constantInt(0).ID }), ScalarKind::Float, 4);
    }

    ShaderValue ShaderWriter::size(ID samplerVariable)
    {
        m_Builder.capability(spv::Capability::ImageQuery);
        const ID image = m_Builder.typeImage(m_Builder.typeFloat(), spv::Dim::Dim2D, false, false, false, 1, spv::ImageFormat::Unknown);
        const ID loaded = m_Builder.op(spv::Op::OpLoad, m_Builder.typeSampledImage(image), { samplerVariable });
        const ID bare = m_Builder.op(spv::Op::OpImage, image, { loaded });
        return value(m_Builder.op(spv::Op::OpImageQuerySizeLod, type(ScalarKind::Int, 2), { bare, constantInt(0).ID }), ScalarKind::Int, 2);
    }

    ShaderWriter::ID ShaderWriter::variable(ScalarKind kind, std::uint32_t components, ShaderValue initial)
    {
        const ID pointer = m_Builder.functionVariable(pointerType(spv::StorageClass::Function, type(kind, components)));
        store(pointer, initial);
        return pointer;
    }

    ShaderWriter::ID ShaderWriter::arrayVariable(std::uint32_t count, ShaderValue initial)
    {
        const ID vec4 = type(ScalarKind::Float, 4);
        const ID arrayType = m_Builder.typeArray(vec4, m_Builder.constantUInt(count));
        const ID pointer = m_Builder.functionVariable(pointerType(spv::StorageClass::Function, arrayType));
        const std::vector<std::uint32_t> elements(count, initial.ID);
        m_Builder.opVoid(spv::Op::OpStore, { pointer, m_Builder.op(spv::Op::OpCompositeConstruct, arrayType, elements) });
        return pointer;
    }

    ShaderWriter::ID ShaderWriter::element(ID array, ShaderValue index)
    {
        return m_Builder.op(spv::Op::OpAccessChain, pointerType(spv::StorageClass::Function, type(ScalarKind::Float, 4)), { array, index.ID });
    }

    ShaderValue ShaderWriter::load(ID pointer, ScalarKind kind, std::uint32_t components)
    {
        return value(m_Builder.op(spv::Op::OpLoad, type(kind, components), { pointer }), kind, components);
    }

    void ShaderWriter::store(ID pointer, ShaderValue stored)
    {
        m_Builder.opVoid(spv::Op::OpStore, { pointer, stored.ID });
    }

    void ShaderWriter::storeMasked(ID pointer, ShaderValue stored, std::uint32_t mask)
    {
        mask &= 0xF;
        if (mask == 0)
        {
            return;
        }
        stored = resize(stored, 4);
        if (mask == 0xF)
        {
            store(pointer, stored);
            return;
        }
        const ShaderValue old = load(pointer, ScalarKind::Float, 4);
        std::array<std::uint32_t, 6> operands{ stored.ID, old.ID };
        for (std::uint32_t i = 0; i < 4; i++)
        {
            operands[2 + i] = (mask >> (3 - i) & 1) ? i : 4 + i;
        }
        store(pointer, value(m_Builder.op(spv::Op::OpVectorShuffle, type(ScalarKind::Float, 4), operands), ScalarKind::Float, 4));
    }

    ShaderValue ShaderWriter::componentAt(ShaderValue source, ShaderValue index)
    {
        if (source.Components == 1)
        {
            return source;
        }
        return value(m_Builder.op(spv::Op::OpVectorExtractDynamic, type(source.Kind, 1), { source.ID, index.ID }), source.Kind, 1);
    }

    ShaderValue ShaderWriter::swizzle(ShaderValue source, std::span<const std::uint32_t> components)
    {
        const auto count = static_cast<std::uint32_t>(components.size());
        if (source.Components == 1)
        {
            return splat(source, count);
        }
        if (count == 1)
        {
            return component(source, components[0]);
        }
        std::vector<std::uint32_t> operands{ source.ID, source.ID };
        operands.insert(operands.end(), components.begin(), components.end());
        return value(m_Builder.op(spv::Op::OpVectorShuffle, type(source.Kind, count), operands), source.Kind, count);
    }

    ShaderValue ShaderWriter::swizzle(ShaderValue source, std::initializer_list<std::uint32_t> components)
    {
        return swizzle(source, std::span<const std::uint32_t>(components.begin(), components.size()));
    }

    ShaderValue ShaderWriter::component(ShaderValue source, std::uint32_t index)
    {
        if (source.Components == 1)
        {
            return source;
        }
        return value(m_Builder.op(spv::Op::OpCompositeExtract, type(source.Kind, 1), { source.ID, index }), source.Kind, 1);
    }

    ShaderValue ShaderWriter::splat(ShaderValue scalar, std::uint32_t components)
    {
        if (components == 1)
        {
            return scalar;
        }
        std::vector<std::uint32_t> operands(components, scalar.ID);
        return value(m_Builder.op(spv::Op::OpCompositeConstruct, type(scalar.Kind, components), operands), scalar.Kind, components);
    }

    ShaderValue ShaderWriter::compose(std::span<const ShaderValue> parts)
    {
        std::uint32_t count = 0;
        std::vector<std::uint32_t> operands;
        for (const ShaderValue& part : parts)
        {
            count += part.Components;
            operands.push_back(part.ID);
        }
        assert(count >= 2 && count <= 4);
        return value(m_Builder.op(spv::Op::OpCompositeConstruct, type(parts[0].Kind, count), operands), parts[0].Kind, count);
    }

    ShaderValue ShaderWriter::compose(std::initializer_list<ShaderValue> parts)
    {
        return compose(std::span<const ShaderValue>(parts.begin(), parts.size()));
    }

    ShaderValue ShaderWriter::resize(ShaderValue source, std::uint32_t components)
    {
        if (source.Components == components)
        {
            return source;
        }
        if (source.Components == 1)
        {
            return splat(source, components);
        }
        if (source.Components > components)
        {
            static constexpr std::array<std::uint32_t, 4> first = { 0, 1, 2, 3 };
            return swizzle(source, std::span(first.data(), components));
        }
        std::vector<ShaderValue> parts{ source };
        const ShaderValue zero = source.Kind == ScalarKind::Float ? constant(0.0f) : constantInt(0);
        for (std::uint32_t i = source.Components; i < components; i++)
        {
            parts.push_back(zero);
        }
        return compose(parts);
    }

    std::pair<ShaderValue, ShaderValue> ShaderWriter::match(ShaderValue a, ShaderValue b)
    {
        const std::uint32_t count = std::max(a.Components, b.Components);
        return { resize(a, count), resize(b, count) };
    }

    ShaderValue ShaderWriter::binary(spv::Op opcode, ShaderValue a, ShaderValue b)
    {
        const auto [left, right] = match(a, b);
        return value(m_Builder.op(opcode, type(left.Kind, left.Components), { left.ID, right.ID }), left.Kind, left.Components);
    }

    ShaderValue ShaderWriter::add(ShaderValue a, ShaderValue b)
    {
        return binary(a.Kind == ScalarKind::Float ? spv::Op::OpFAdd : spv::Op::OpIAdd, a, b);
    }

    ShaderValue ShaderWriter::subtract(ShaderValue a, ShaderValue b)
    {
        return binary(a.Kind == ScalarKind::Float ? spv::Op::OpFSub : spv::Op::OpISub, a, b);
    }

    ShaderValue ShaderWriter::multiply(ShaderValue a, ShaderValue b)
    {
        return binary(a.Kind == ScalarKind::Float ? spv::Op::OpFMul : spv::Op::OpIMul, a, b);
    }

    ShaderValue ShaderWriter::divide(ShaderValue a, ShaderValue b)
    {
        return binary(spv::Op::OpFDiv, a, b);
    }

    ShaderValue ShaderWriter::negate(ShaderValue a)
    {
        return value(m_Builder.op(spv::Op::OpFNegate, type(a.Kind, a.Components), { a.ID }), a.Kind, a.Components);
    }

    ShaderValue ShaderWriter::dot(ShaderValue a, ShaderValue b)
    {
        const auto [left, right] = match(a, b);
        if (left.Components == 1)
        {
            return multiply(left, right);
        }
        return value(m_Builder.op(spv::Op::OpDot, type(ScalarKind::Float, 1), { left.ID, right.ID }), ScalarKind::Float, 1);
    }

    ShaderValue ShaderWriter::minimum(ShaderValue a, ShaderValue b)
    {
        const auto [left, right] = match(a, b);
        return value(m_Builder.glsl(type(ScalarKind::Float, left.Components), GLSLstd450FMin, { left.ID, right.ID }), ScalarKind::Float, left.Components);
    }

    ShaderValue ShaderWriter::maximum(ShaderValue a, ShaderValue b)
    {
        const auto [left, right] = match(a, b);
        return value(m_Builder.glsl(type(ScalarKind::Float, left.Components), GLSLstd450FMax, { left.ID, right.ID }), ScalarKind::Float, left.Components);
    }

    ShaderValue ShaderWriter::power(ShaderValue a, ShaderValue b)
    {
        const auto [left, right] = match(a, b);
        return value(m_Builder.glsl(type(ScalarKind::Float, left.Components), GLSLstd450Pow, { left.ID, right.ID }), ScalarKind::Float, left.Components);
    }

    ShaderValue ShaderWriter::clamp(ShaderValue source, float low, float high)
    {
        const ShaderValue lowValue = splat(constant(low), source.Components);
        const ShaderValue highValue = splat(constant(high), source.Components);
        return value(m_Builder.glsl(type(ScalarKind::Float, source.Components), GLSLstd450FClamp, { source.ID, lowValue.ID, highValue.ID }), ScalarKind::Float, source.Components);
    }

    ShaderValue ShaderWriter::mix(ShaderValue a, ShaderValue b, ShaderValue weight)
    {
        const std::uint32_t count = std::max({ a.Components, b.Components, weight.Components });
        a = resize(a, count);
        b = resize(b, count);
        weight = resize(weight, count);
        return value(m_Builder.glsl(type(ScalarKind::Float, count), GLSLstd450FMix, { a.ID, b.ID, weight.ID }), ScalarKind::Float, count);
    }

    ShaderValue ShaderWriter::extended(GLSLstd450 instruction, ShaderValue source)
    {
        return value(m_Builder.glsl(type(source.Kind, source.Components), instruction, { source.ID }), source.Kind, source.Components);
    }

    ShaderValue ShaderWriter::squareRoot(ShaderValue source)
    {
        return extended(GLSLstd450Sqrt, source);
    }

    ShaderValue ShaderWriter::round(ShaderValue source)
    {
        return extended(GLSLstd450Round, source);
    }

    ShaderValue ShaderWriter::sign(ShaderValue source)
    {
        return extended(GLSLstd450FSign, source);
    }

    ShaderValue ShaderWriter::smoothStep(ShaderValue low, ShaderValue high, ShaderValue source)
    {
        const std::uint32_t count = source.Components;
        return value(m_Builder.glsl(type(ScalarKind::Float, count), GLSLstd450SmoothStep, { resize(low, count).ID, resize(high, count).ID, source.ID }), ScalarKind::Float, count);
    }

    ShaderValue ShaderWriter::derivativeX(ShaderValue source)
    {
        return value(m_Builder.op(spv::Op::OpDPdx, type(ScalarKind::Float, source.Components), { source.ID }), ScalarKind::Float, source.Components);
    }

    ShaderValue ShaderWriter::derivativeY(ShaderValue source)
    {
        return value(m_Builder.op(spv::Op::OpDPdy, type(ScalarKind::Float, source.Components), { source.ID }), ScalarKind::Float, source.Components);
    }

    ShaderValue ShaderWriter::floor(ShaderValue source)
    {
        return extended(GLSLstd450Floor, source);
    }

    ShaderValue ShaderWriter::absolute(ShaderValue source)
    {
        return extended(GLSLstd450FAbs, source);
    }

    ShaderValue ShaderWriter::exp2(ShaderValue source)
    {
        return extended(GLSLstd450Exp2, source);
    }

    ShaderValue ShaderWriter::log2(ShaderValue source)
    {
        return extended(GLSLstd450Log2, source);
    }

    ShaderValue ShaderWriter::compare(spv::Op opcode, ShaderValue a, ShaderValue b)
    {
        const auto [left, right] = match(a, b);
        return value(m_Builder.op(opcode, type(ScalarKind::Bool, left.Components), { left.ID, right.ID }), ScalarKind::Bool, left.Components);
    }

    ShaderValue ShaderWriter::logicalAnd(ShaderValue a, ShaderValue b)
    {
        return binary(spv::Op::OpLogicalAnd, a, b);
    }

    ShaderValue ShaderWriter::logicalOr(ShaderValue a, ShaderValue b)
    {
        return binary(spv::Op::OpLogicalOr, a, b);
    }

    ShaderValue ShaderWriter::logicalNot(ShaderValue a)
    {
        return value(m_Builder.op(spv::Op::OpLogicalNot, type(ScalarKind::Bool, a.Components), { a.ID }), ScalarKind::Bool, a.Components);
    }

    ShaderValue ShaderWriter::isNaN(ShaderValue source)
    {
        return value(m_Builder.op(spv::Op::OpIsNan, type(ScalarKind::Bool, source.Components), { source.ID }), ScalarKind::Bool, source.Components);
    }

    ShaderValue ShaderWriter::isInfinite(ShaderValue source)
    {
        return value(m_Builder.op(spv::Op::OpIsInf, type(ScalarKind::Bool, source.Components), { source.ID }), ScalarKind::Bool, source.Components);
    }

    ShaderValue ShaderWriter::select(ShaderValue condition, ShaderValue whenTrue, ShaderValue whenFalse)
    {
        auto [left, right] = match(whenTrue, whenFalse);
        // Before SPIR-V 1.4 a vector is chosen with a condition of as many components.
        condition = resize(condition, left.Components);
        return value(m_Builder.op(spv::Op::OpSelect, type(left.Kind, left.Components), { condition.ID, left.ID, right.ID }), left.Kind, left.Components);
    }

    ShaderValue ShaderWriter::toFloat(ShaderValue condition)
    {
        return select(condition, splat(constant(1.0f), condition.Components), splat(constant(0.0f), condition.Components));
    }

    ShaderValue ShaderWriter::convertToInt(ShaderValue source)
    {
        return value(m_Builder.op(spv::Op::OpConvertFToS, type(ScalarKind::Int, source.Components), { source.ID }), ScalarKind::Int, source.Components);
    }

    ShaderValue ShaderWriter::convertToFloat(ShaderValue source)
    {
        const spv::Op opcode = source.Kind == ScalarKind::UInt ? spv::Op::OpConvertUToF : spv::Op::OpConvertSToF;
        return value(m_Builder.op(opcode, type(ScalarKind::Float, source.Components), { source.ID }), ScalarKind::Float, source.Components);
    }

    ShaderValue ShaderWriter::bitcast(ShaderValue source, ScalarKind kind)
    {
        return value(m_Builder.op(spv::Op::OpBitcast, type(kind, source.Components), { source.ID }), kind, source.Components);
    }

    ShaderValue ShaderWriter::integer(spv::Op opcode, ShaderValue a, ShaderValue b)
    {
        return binary(opcode, a, b);
    }

    ShaderValue ShaderWriter::bits(ShaderValue source, std::uint32_t bit, std::uint32_t length)
    {
        return bits(source, constantUInt(bit), length);
    }

    ShaderValue ShaderWriter::bits(ShaderValue source, ShaderValue bit, std::uint32_t length)
    {
        const ShaderValue count = source.Kind == ScalarKind::Int ? constantInt(static_cast<std::int32_t>(length)) : constantUInt(length);
        const spv::Op opcode = source.Kind == ScalarKind::Int ? spv::Op::OpBitFieldSExtract : spv::Op::OpBitFieldUExtract;
        return value(m_Builder.op(opcode, type(source.Kind, source.Components), { source.ID, bit.ID, count.ID }), source.Kind, source.Components);
    }

    ShaderValue ShaderWriter::bitSet(ShaderValue source, std::uint32_t bit)
    {
        const ShaderValue one = source.Kind == ScalarKind::Int ? constantInt(1) : constantUInt(1);
        return compare(spv::Op::OpIEqual, bits(source, bit, 1), one);
    }

    ShaderValue ShaderWriter::equals(ShaderValue source, std::uint32_t number)
    {
        const ShaderValue other = source.Kind == ScalarKind::Int ? constantInt(static_cast<std::int32_t>(number)) : constantUInt(number);
        return compare(spv::Op::OpIEqual, source, other);
    }

    ShaderWriter::ID ShaderWriter::beginSelection(ShaderValue condition, ID body)
    {
        const ID merge = m_Builder.reserve();
        m_Builder.opVoid(spv::Op::OpSelectionMerge, { merge, word(spv::SelectionControlMask::MaskNone) });
        m_Builder.opVoid(spv::Op::OpBranchConditional, { condition.ID, body, merge });
        return merge;
    }

    void ShaderWriter::endSelection(ID merge)
    {
        m_Builder.opVoid(spv::Op::OpBranch, { merge });
        m_Builder.block(merge);
    }

    ShaderWriter::Loop ShaderWriter::beginLoop(ID counter, ShaderValue count)
    {
        const Loop blocks{ m_Builder.reserve(), m_Builder.reserve(), m_Builder.reserve() };
        const ID body = m_Builder.reserve();
        m_Builder.opVoid(spv::Op::OpBranch, { blocks.Header });
        m_Builder.block(blocks.Header);
        const ShaderValue running = compare(spv::Op::OpSLessThan, load(counter, ScalarKind::Int, 1), count);
        m_Builder.opVoid(spv::Op::OpLoopMerge, { blocks.Merge, blocks.Continue, word(spv::LoopControlMask::MaskNone) });
        m_Builder.opVoid(spv::Op::OpBranchConditional, { running.ID, body, blocks.Merge });
        m_Builder.block(body);
        return blocks;
    }

    void ShaderWriter::endLoop(const Loop& blocks, ID counter)
    {
        m_Builder.opVoid(spv::Op::OpBranch, { blocks.Continue });
        m_Builder.block(blocks.Continue);
        store(counter, add(load(counter, ScalarKind::Int, 1), constantInt(1)));
        m_Builder.opVoid(spv::Op::OpBranch, { blocks.Header });
        m_Builder.block(blocks.Merge);
    }

    void ShaderWriter::discardIf(ShaderValue condition)
    {
        const ID kill = m_Builder.reserve();
        const ID merge = m_Builder.reserve();
        m_Builder.opVoid(spv::Op::OpSelectionMerge, { merge, word(spv::SelectionControlMask::MaskNone) });
        m_Builder.opVoid(spv::Op::OpBranchConditional, { condition.ID, kill, merge });
        m_Builder.block(kill);
        m_Builder.opVoid(spv::Op::OpKill);
        m_Builder.block(merge);
    }

    std::vector<std::uint32_t> ShaderWriter::finish()
    {
        m_Builder.opVoid(spv::Op::OpReturn);
        m_Builder.endFunction();
        m_Builder.entryPoint(m_Model, m_Main, "main", m_Interface);
        if (m_Model == spv::ExecutionModel::Fragment)
        {
            m_Builder.executionMode(m_Main, spv::ExecutionMode::OriginUpperLeft);
            if (m_ReplacesDepth)
            {
                m_Builder.executionMode(m_Main, spv::ExecutionMode::DepthReplacing);
            }
        }
        return m_Builder.finish();
    }
}
