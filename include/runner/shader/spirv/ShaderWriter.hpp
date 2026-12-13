#pragma once

#include <runner/Export.hpp>

#include <runner/shader/spirv/SPIRVBuilder.hpp>

#include <array>
#include <cstdint>
#include <initializer_list>
#include <span>
#include <string_view>
#include <vector>

namespace runner::shader
{
    // The scalar kind of a value a shader computes.
    enum class ScalarKind : std::uint8_t
    {
        Float,
        Int,
        UInt,
        Bool
    };

    // A value of the function being written: its ID, its scalar kind and its component
    // count, from 1 (a scalar) to 4.
    struct ShaderValue
    {
        SPIRVBuilder::ID ID = 0;
        ScalarKind Kind = ScalarKind::Float;
        std::uint32_t Components = 1;
    };

    // Writes one shader's main function over SPIRVBuilder with typed values, so that
    // translators state the arithmetic instead of SPIR-V's operand lists. Scalars mix
    // with vectors where GLSL would allow it: they are spread across the components first.
    class RUNNER_API ShaderWriter
    {
    public:
        using ID = SPIRVBuilder::ID;

        explicit ShaderWriter(spv::ExecutionModel executionModel);

        SPIRVBuilder& GetBuilder() noexcept
        {
            return builder;
        }

        // Types.
        ID Type(ScalarKind kind, std::uint32_t components = 1);
        ID PointerType(spv::StorageClass storage, ID type);

        // Constants.
        ShaderValue Constant(float value);
        ShaderValue Constant(std::initializer_list<float> values);
        ShaderValue ConstantInt(std::int32_t value);
        ShaderValue ConstantUInt(std::uint32_t value);
        ShaderValue ConstantBool(bool value);

        // Interface variables, decorated with their location or built-in, and listed for
        // the entry point.
        ID Input(ScalarKind kind, std::uint32_t components, std::uint32_t location, bool flat = false);
        ID Output(ScalarKind kind, std::uint32_t components, std::uint32_t location, bool flat = false);
        ID BuiltInInput(spv::BuiltIn builtIn, ScalarKind kind, std::uint32_t components);
        // An output to FragDepth declares that the fragment shader replaces depth.
        ID BuiltInOutput(spv::BuiltIn builtIn, ScalarKind kind, std::uint32_t components);

        // A uniform block of vec4 arrays, in std140 layout, at a descriptor set and
        // binding. Returns the block variable; members are reached with Member().
        ID UniformBlock(std::uint32_t set, std::uint32_t binding, std::span<const std::uint32_t> vec4ArrayLengths, std::string_view name);
        // The same, with each member's arrays of four floats or of four unsigned integers,
        // as kinds says.
        ID UniformBlock(std::uint32_t set, std::uint32_t binding, std::span<const std::uint32_t> vec4ArrayLengths, std::span<const ScalarKind> kinds, std::string_view name);
        // Element index of member array of a block from UniformBlock.
        ShaderValue Member(ID block, std::uint32_t member, ShaderValue index);
        ShaderValue Member(ID block, std::uint32_t member, std::uint32_t index);

        // A combined image and sampler at a descriptor set and binding.
        ID Sampler(std::uint32_t set, std::uint32_t binding, spv::Dim dimension);
        // Samples with implicit level of detail; coordinates as the dimension needs.
        ShaderValue Sample(ID sampler, spv::Dim dimension, ShaderValue coordinates);
        // Samples 2D or 3D with coordinates divided by their last component first.
        ShaderValue SampleProjected(ID sampler, ShaderValue coordinates);
        // Samples at an explicit level of detail.
        ShaderValue SampleLevel(ID sampler, spv::Dim dimension, ShaderValue coordinates, float level);
        ShaderValue SampleLevel(ID sampler, spv::Dim dimension, ShaderValue coordinates, ShaderValue level);
        // A 2D sampler's texel at integer coordinates of its first level, unfiltered.
        ShaderValue Fetch(ID sampler, ShaderValue texel);
        // A 2D sampler's first level's width and height, as signed integers.
        ShaderValue QuerySize(ID sampler);

        // A Function variable of the main function, with an initial value.
        ID Variable(ScalarKind kind, std::uint32_t components, ShaderValue initial);
        ShaderValue Load(ID pointer, ScalarKind kind, std::uint32_t components);
        void Store(ID pointer, ShaderValue value);
        // Stores the components of a 4-component value that mask selects (x is bit 3, as
        // the NV2A's write masks have it) into a 4-component variable.
        void StoreMasked(ID pointer, ShaderValue value, std::uint32_t mask);

        // A Function array of count vec4s, each starting as initial, and the pointer to its
        // element index, for load and store.
        ID ArrayVariable(std::uint32_t count, ShaderValue initial);
        ID Element(ID array, ShaderValue index);

        // Components.
        // The component at a computed index.
        ShaderValue ComponentAt(ShaderValue value, ShaderValue index);
        ShaderValue Swizzle(ShaderValue value, std::span<const std::uint32_t> components);
        ShaderValue Swizzle(ShaderValue value, std::initializer_list<std::uint32_t> components);
        ShaderValue Component(ShaderValue value, std::uint32_t index);
        ShaderValue Splat(ShaderValue scalar, std::uint32_t components);
        ShaderValue Compose(std::span<const ShaderValue> parts);
        ShaderValue Compose(std::initializer_list<ShaderValue> parts);
        // A value with the component count, spreading a scalar or dropping components.
        ShaderValue Resize(ShaderValue value, std::uint32_t components);

        // Arithmetic, on floats unless noted.
        ShaderValue Add(ShaderValue a, ShaderValue b);
        ShaderValue Subtract(ShaderValue a, ShaderValue b);
        ShaderValue Multiply(ShaderValue a, ShaderValue b);
        ShaderValue Divide(ShaderValue a, ShaderValue b);
        ShaderValue Negate(ShaderValue a);
        ShaderValue Dot(ShaderValue a, ShaderValue b);
        ShaderValue Minimum(ShaderValue a, ShaderValue b);
        ShaderValue Maximum(ShaderValue a, ShaderValue b);
        // a to the power of b, undefined for a below zero.
        ShaderValue Power(ShaderValue a, ShaderValue b);
        ShaderValue Clamp(ShaderValue value, float low, float high);
        ShaderValue Mix(ShaderValue a, ShaderValue b, ShaderValue weight);
        ShaderValue Extended(GLSLstd450 instruction, ShaderValue value);
        ShaderValue Floor(ShaderValue value);
        ShaderValue Absolute(ShaderValue value);
        ShaderValue Exp2(ShaderValue value);
        ShaderValue Log2(ShaderValue value);
        ShaderValue SquareRoot(ShaderValue value);
        ShaderValue Round(ShaderValue value);
        ShaderValue Sign(ShaderValue value);
        // Hermite interpolation of value between low and high, as GLSL's smoothstep.
        ShaderValue SmoothStep(ShaderValue low, ShaderValue high, ShaderValue value);
        // A fragment shader's derivatives of value along the window's x and y.
        ShaderValue DerivativeX(ShaderValue value);
        ShaderValue DerivativeY(ShaderValue value);

        // Comparisons, giving booleans with the operands' component count.
        ShaderValue Compare(spv::Op opcode, ShaderValue a, ShaderValue b);
        ShaderValue LogicalAnd(ShaderValue a, ShaderValue b);
        ShaderValue LogicalOr(ShaderValue a, ShaderValue b);
        ShaderValue LogicalNot(ShaderValue a);
        ShaderValue IsNaN(ShaderValue value);
        ShaderValue IsInfinite(ShaderValue value);
        // condition ? whenTrue : whenFalse, a scalar condition choosing whole vectors.
        ShaderValue Select(ShaderValue condition, ShaderValue whenTrue, ShaderValue whenFalse);
        // 1.0 where condition holds, 0.0 where not.
        ShaderValue ToFloat(ShaderValue condition);

        // Conversions.
        ShaderValue ConvertToInt(ShaderValue value);
        ShaderValue ConvertToFloat(ShaderValue value);
        ShaderValue Bitcast(ShaderValue value, ScalarKind kind);
        ShaderValue Integer(spv::Op opcode, ShaderValue a, ShaderValue b);

        // Integers: a field of length bits from bit up, and a test of one bit.
        ShaderValue Bits(ShaderValue value, std::uint32_t bit, std::uint32_t length);
        ShaderValue Bits(ShaderValue value, ShaderValue bit, std::uint32_t length);
        ShaderValue BitSet(ShaderValue value, std::uint32_t bit);
        // value == number, for an integer value.
        ShaderValue Equals(ShaderValue value, std::uint32_t number);

        // Discards the fragment where condition holds.
        void DiscardIf(ShaderValue condition);

        // Structured control flow. Values made inside a branch or loop stay there; results
        // leave through variables.
        template <typename Then>
        void IfThen(ShaderValue condition, Then&& then)
        {
            const ID body = builder.Reserve();
            const ID merge = BeginSelection(condition, body);
            builder.Block(body);
            then();
            EndSelection(merge);
        }

        template <typename Then, typename Else>
        void IfElse(ShaderValue condition, Then&& then, Else&& otherwise)
        {
            const ID thenBlock = builder.Reserve();
            const ID elseBlock = builder.Reserve();
            const ID merge = builder.Reserve();
            builder.OpVoid(spv::Op::OpSelectionMerge, { merge, 0 });
            builder.OpVoid(spv::Op::OpBranchConditional, { condition.ID, thenBlock, elseBlock });
            builder.Block(thenBlock);
            then();
            builder.OpVoid(spv::Op::OpBranch, { merge });
            builder.Block(elseBlock);
            otherwise();
            EndSelection(merge);
        }

        // for (int i = 0; i < count; i++) body(i), count a signed integer.
        template <typename Body>
        void Loop(ShaderValue count, Body&& body)
        {
            const ID counter = Variable(ScalarKind::Int, 1, ConstantInt(0));
            const LoopBlocks blocks = BeginLoop(counter, count);
            body(Load(counter, ScalarKind::Int, 1));
            EndLoop(blocks, counter);
        }

        // Ends main and returns the module.
        std::vector<std::uint32_t> Finish();

    private:
        ShaderValue Value(ID id, ScalarKind kind, std::uint32_t components) const noexcept
        {
            return { id, kind, components };
        }

        // Both operands with one component count, the larger, spreading scalars.
        std::pair<ShaderValue, ShaderValue> Match(ShaderValue a, ShaderValue b);
        ShaderValue Binary(spv::Op opcode, ShaderValue a, ShaderValue b);
        ID InterfaceVariable(spv::StorageClass storage, ScalarKind kind, std::uint32_t components);

        struct LoopBlocks
        {
            ID Header;
            ID Continue;
            ID Merge;
        };

        // Opens a selection whose true branch is body; returns its merge block.
        ID BeginSelection(ShaderValue condition, ID body);
        void EndSelection(ID merge);
        LoopBlocks BeginLoop(ID counter, ShaderValue count);
        void EndLoop(const LoopBlocks& blocks, ID counter);

        SPIRVBuilder builder;
        spv::ExecutionModel model;
        ID main = 0;
        std::vector<ID> interface;
        std::vector<ID> stridedArrays;
        // The members' kinds of each uniform block with unsigned members.
        std::vector<std::pair<ID, std::vector<ScalarKind>>> blockKinds;
        // Whether a fragment shader writes FragDepth, which its execution mode declares.
        bool replacesDepth = false;
    };
}
