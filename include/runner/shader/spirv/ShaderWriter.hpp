#pragma once

#include <runner/Export.hpp>

#include <runner/shader/spirv/SPIRVBuilder.hpp>

#include <array>
#include <cstdint>
#include <initializer_list>
#include <span>
#include <string_view>
#include <vector>

/// Constructs portable SPIR-V modules and translates graphics state to shader code.
namespace runner::shader
{
    /// The scalar kind of a value a shader computes.
    enum class ScalarKind : std::uint8_t
    {
        Float, ///< 32-bit floating-point component.
        Int,   ///< Signed 32-bit integer component.
        UInt,  ///< Unsigned 32-bit integer component.
        Bool   ///< Logical value used by comparisons and control flow.
    };

    /// Scalar or vector result in the current function, identified by its module-local ID and component type.
    struct ShaderValue
    {
        SPIRVBuilder::ID ID = 0;             ///< Result ID in the originating module, zero for an unset value.
        ScalarKind Kind = ScalarKind::Float; ///< Scalar type shared by every component.
        std::uint32_t Components = 1;        ///< One for a scalar, two to four for a vector.
    };

    /// Writes a shader's main function over SPIRVBuilder using typed values. Arithmetic accepts scalars with
    /// vectors where GLSL permits it by replicating the scalar across the vector first.
    class RUNNER_API ShaderWriter
    {
    public:
        /// Identifier local to this writer's SPIR-V module.
        using ID = SPIRVBuilder::ID;

        /// Opens the module's parameterless main function for instruction emission.
        ///
        /// @param executionModel Shader stage to declare when finishing the entry point.
        explicit ShaderWriter(spv::ExecutionModel executionModel);

        /// Accesses the same module for lower-level instructions.
        ///
        /// @return Borrowed builder that remains owned by this writer.
        SPIRVBuilder& GetBuilder() noexcept
        {
            return builder;
        }

        /// Reuses or declares the scalar or vector type for a shader value.
        ///
        /// @param kind Scalar kind of each component.
        /// @param components Component count, one for a scalar or two to four for a vector.
        /// @return Type ID in this module.
        ID Type(ScalarKind kind, std::uint32_t components = 1);
        /// Declares a pointer with the storage class of its target.
        ///
        /// @param storage Storage class of the referenced variable.
        /// @param type Pointee type ID.
        /// @return Pointer type ID.
        ID PointerType(spv::StorageClass storage, ID type);

        /// Embeds a floating-point literal.
        ///
        /// @param value Number to represent.
        /// @return Scalar float constant.
        ShaderValue Constant(float value);
        /// Builds a floating-point constant from its components.
        ///
        /// @param values One to four literals in component order.
        /// @return Scalar for one element, otherwise a constant vector.
        ShaderValue Constant(std::initializer_list<float> values);
        /// Embeds a signed 32-bit literal.
        ///
        /// @param value Signed number to represent.
        /// @return Scalar signed constant.
        ShaderValue ConstantInt(std::int32_t value);
        /// Embeds an unsigned 32-bit literal.
        ///
        /// @param value Unsigned number to represent.
        /// @return Scalar unsigned constant.
        ShaderValue ConstantUInt(std::uint32_t value);
        /// Embeds a logical literal.
        ///
        /// @param value Truth value to represent.
        /// @return Scalar Boolean constant.
        ShaderValue ConstantBool(bool value);

        /// Declares a location-based input in the entry point interface.
        ///
        /// @param kind Scalar kind of each component.
        /// @param components Component count, one for a scalar or two to four for a vector.
        /// @param location Interface location shared with the previous or next pipeline stage.
        /// @param flat Whether the value bypasses interpolation.
        /// @return Variable ID to read with Load.
        ID Input(ScalarKind kind, std::uint32_t components, std::uint32_t location, bool flat = false);
        /// Declares a location-based output in the entry point interface.
        ///
        /// @param kind Scalar kind of each component.
        /// @param components Component count, one for a scalar or two to four for a vector.
        /// @param location Interface location shared with the previous or next pipeline stage.
        /// @param flat Whether the value bypasses interpolation.
        /// @return Variable ID to write with Store.
        ID Output(ScalarKind kind, std::uint32_t components, std::uint32_t location, bool flat = false);
        /// Registers a built-in input for the current shader stage.
        ///
        /// @param builtIn SPIR-V built-in semantic for this stage.
        /// @param kind Scalar kind of each component.
        /// @param components Component count, one for a scalar or two to four for a vector.
        /// @return Variable ID to read with Load.
        ID BuiltInInput(spv::BuiltIn builtIn, ScalarKind kind, std::uint32_t components);
        /// Registers a built-in output, also enabling depth replacement for FragDepth.
        ///
        /// @param builtIn SPIR-V built-in semantic for this stage.
        /// @param kind Scalar kind of each component.
        /// @param components Component count, one for a scalar or two to four for a vector.
        /// @return Variable ID to write with Store.
        ID BuiltInOutput(spv::BuiltIn builtIn, ScalarKind kind, std::uint32_t components);

        /// Declares a std140 uniform block made of floating-point vec4 arrays.
        ///
        /// @param set Descriptor set number.
        /// @param binding Descriptor slot within the set.
        /// @param vec4ArrayLengths Number of four-component vectors in each member, in block order.
        /// @param name Diagnostic name for the block variable.
        /// @return Block variable for use with Member.
        ID UniformBlock(std::uint32_t set, std::uint32_t binding, std::span<const std::uint32_t> vec4ArrayLengths, std::string_view name);
        /// Declares a std140 block with an element kind per four-component array.
        ///
        /// @param set Descriptor set number.
        /// @param binding Descriptor slot within the set.
        /// @param vec4ArrayLengths Number of four-component vectors in each member, in block order.
        /// @param kinds Float or UInt per member, defaulting to Float for omitted entries.
        /// @param name Diagnostic name for the block variable.
        /// @return Block variable for use with Member.
        ID UniformBlock(std::uint32_t set, std::uint32_t binding, std::span<const std::uint32_t> vec4ArrayLengths, std::span<const ScalarKind> kinds, std::string_view name);
        /// Loads a uniform array element at a shader-computed index.
        ///
        /// @param block Uniform variable returned by UniformBlock.
        /// @param member Zero-based member array number.
        /// @param index In-range element subscript within that member.
        /// @return Four components of the member's declared kind.
        ShaderValue Member(ID block, std::uint32_t member, ShaderValue index);
        /// Loads a uniform array element at a fixed index.
        ///
        /// @param block Uniform variable returned by UniformBlock.
        /// @param member Zero-based member array number.
        /// @param index In-range element subscript within that member.
        /// @return Four components of the member's declared kind.
        ShaderValue Member(ID block, std::uint32_t member, std::uint32_t index);

        /// Declares a combined image and sampler for floating-point samples.
        ///
        /// @param set Descriptor set number.
        /// @param binding Descriptor slot within the set.
        /// @param dimension Shape of the sampled image.
        /// @return Descriptor variable ID.
        ID Sampler(std::uint32_t set, std::uint32_t binding, spv::Dim dimension);
        /// Emits a filtered texture lookup with implicit level of detail.
        ///
        /// @param sampler Combined image and sampler variable.
        /// @param dimension Shape of the sampled image.
        /// @param coordinates Floating-point coordinates matching the image dimension.
        /// @return Four floating-point sample components.
        ShaderValue Sample(ID sampler, spv::Dim dimension, ShaderValue coordinates);
        /// Projects coordinates by their final component before an implicit-level lookup.
        ///
        /// @param sampler Combined 2D or 3D sampler variable.
        /// @param coordinates Three components for 2D or four for 3D, with the divisor last.
        /// @return Four floating-point sample components.
        ShaderValue SampleProjected(ID sampler, ShaderValue coordinates);
        /// Samples at a fixed level of detail.
        ///
        /// @param sampler Combined image and sampler variable.
        /// @param dimension Shape of the sampled image.
        /// @param coordinates Floating-point coordinates matching the image dimension.
        /// @param level Floating-point mip level.
        /// @return Four floating-point sample components.
        ShaderValue SampleLevel(ID sampler, spv::Dim dimension, ShaderValue coordinates, float level);
        /// Samples at a shader-computed level of detail.
        ///
        /// @param sampler Combined image and sampler variable.
        /// @param dimension Shape of the sampled image.
        /// @param coordinates Floating-point coordinates matching the image dimension.
        /// @param level Floating-point mip level.
        /// @return Four floating-point sample components.
        ShaderValue SampleLevel(ID sampler, spv::Dim dimension, ShaderValue coordinates, ShaderValue level);
        /// Reads an unfiltered 2D texel at mip level zero.
        ///
        /// @param sampler Combined 2D sampler variable.
        /// @param texel Two integer texel coordinates.
        /// @return Four floating-point texel components.
        ShaderValue Fetch(ID sampler, ShaderValue texel);
        /// Queries the base level of a 2D texture.
        ///
        /// @param sampler Combined 2D sampler variable.
        /// @return Width and height in texels as a signed integer pair.
        ShaderValue QuerySize(ID sampler);

        /// Allocates a local in main and initializes it at the current instruction.
        ///
        /// @param kind Scalar kind of each component.
        /// @param components Component count, one for a scalar or two to four for a vector.
        /// @param initial Starting value matching the declared variable type.
        /// @return Pointer ID for Load or Store.
        ID Variable(ScalarKind kind, std::uint32_t components, ShaderValue initial);
        /// Reads a scalar or vector through a pointer of the specified type.
        ///
        /// @param pointer Source pointer ID.
        /// @param kind Scalar kind of each component.
        /// @param components Component count, one for a scalar or two to four for a vector.
        /// @return Value of the referenced variable.
        ShaderValue Load(ID pointer, ScalarKind kind, std::uint32_t components);
        /// Assigns a value to a shader variable.
        ///
        /// @param pointer Destination pointer ID.
        /// @param value Value matching the pointee type.
        void Store(ID pointer, ShaderValue value);
        /// Updates selected lanes of a float vec4 while retaining the other lanes.
        ///
        /// @param pointer Destination pointer ID.
        /// @param value Source vec4 or scalar to replicate.
        /// @param mask NV2A mask with x in bit 3 through w in bit 0. A zero mask writes nothing.
        void StoreMasked(ID pointer, ShaderValue value, std::uint32_t mask);

        /// Creates a local array of float vec4s with a shared initial value.
        ///
        /// @param count Number of vectors in the array.
        /// @param initial Float vec4 stored in each element.
        /// @return Array pointer for Element.
        ID ArrayVariable(std::uint32_t count, ShaderValue initial);
        /// Computes a pointer into a local array.
        ///
        /// @param array Array pointer from ArrayVariable.
        /// @param index In-range integer subscript computed by the shader.
        /// @return Float vec4 pointer suitable for Load and Store.
        ID Element(ID array, ShaderValue index);

        /// Extracts one component at a shader-computed index.
        ///
        /// @param value Vector to index or scalar to pass through.
        /// @param index In-range integer subscript.
        /// @return Selected scalar, or the input itself for a scalar.
        ShaderValue ComponentAt(ShaderValue value, ShaderValue index);
        /// Selects or repeats components in the requested order.
        ///
        /// @param value Source vector, or a scalar to replicate.
        /// @param components One to four zero-based component indices.
        /// @return Scalar or vector of the source kind.
        ShaderValue Swizzle(ShaderValue value, std::span<const std::uint32_t> components);
        /// Selects or repeats components in the requested order.
        ///
        /// @param value Source vector, or a scalar to replicate.
        /// @param components One to four zero-based component indices.
        /// @return Scalar or vector of the source kind.
        ShaderValue Swizzle(ShaderValue value, std::initializer_list<std::uint32_t> components);
        /// Extracts a fixed component.
        ///
        /// @param value Source vector or scalar.
        /// @param index Zero-based component within the vector.
        /// @return Selected scalar, or the input itself for a scalar.
        ShaderValue Component(ShaderValue value, std::uint32_t index);
        /// Replicates a scalar across the requested width.
        ///
        /// @param scalar Value to repeat.
        /// @param components Result width, one to four.
        /// @return Original scalar for width one or a vector of identical components.
        ShaderValue Splat(ShaderValue scalar, std::uint32_t components);
        /// Concatenates scalars and vectors without converting their components.
        ///
        /// @param parts Values of the same scalar kind totaling two to four components.
        /// @return Vector with the parts in the supplied order.
        ShaderValue Compose(std::span<const ShaderValue> parts);
        /// Concatenates scalars and vectors without converting their components.
        ///
        /// @param parts Values of the same scalar kind totaling two to four components.
        /// @return Vector with the parts in the supplied order.
        ShaderValue Compose(std::initializer_list<ShaderValue> parts);
        /// Adjusts the width by replicating a scalar, taking leading lanes or appending zeros.
        ///
        /// @param value Source value.
        /// @param components Desired width, one to four.
        /// @return Value with the requested component count.
        ShaderValue Resize(ShaderValue value, std::uint32_t components);

        /// Adds corresponding floating-point or integer components.
        ///
        /// @param a First addend.
        /// @param b Second addend of the same scalar kind.
        /// @return Component sums.
        ShaderValue Add(ShaderValue a, ShaderValue b);
        /// Subtracts corresponding floating-point or integer components.
        ///
        /// @param a Minuend.
        /// @param b Subtrahend of the same scalar kind.
        /// @return Component differences.
        ShaderValue Subtract(ShaderValue a, ShaderValue b);
        /// Multiplies corresponding floating-point or integer components.
        ///
        /// @param a First factor.
        /// @param b Second factor of the same scalar kind.
        /// @return Component products.
        ShaderValue Multiply(ShaderValue a, ShaderValue b);
        /// Emits floating-point division for each component.
        ///
        /// @param a Dividend.
        /// @param b Divisor.
        /// @return Component quotients.
        ShaderValue Divide(ShaderValue a, ShaderValue b);
        /// Reverses the sign of each floating-point component.
        ///
        /// @param a Scalar or vector to negate.
        /// @return Negated value.
        ShaderValue Negate(ShaderValue a);
        /// Computes a floating-point inner product.
        ///
        /// @param a First operand.
        /// @param b Second operand.
        /// @return Sum of component products, or a single product for two scalars.
        ShaderValue Dot(ShaderValue a, ShaderValue b);
        /// Takes the lesser value at each component.
        ///
        /// @param a First floating-point operand.
        /// @param b Second floating-point operand.
        /// @return Component minima.
        ShaderValue Minimum(ShaderValue a, ShaderValue b);
        /// Takes the greater value at each component.
        ///
        /// @param a First floating-point operand.
        /// @param b Second floating-point operand.
        /// @return Component maxima.
        ShaderValue Maximum(ShaderValue a, ShaderValue b);
        /// Raises each base component to the matching exponent.
        ///
        /// @param a Floating-point base.
        /// @param b Floating-point exponent.
        /// @return Component powers, undefined for negative bases.
        ShaderValue Power(ShaderValue a, ShaderValue b);
        /// Bounds each floating-point component to a constant interval.
        ///
        /// @param value Scalar or vector to bound.
        /// @param low Lower endpoint.
        /// @param high Upper endpoint, at least @p low.
        /// @return Value limited to the inclusive interval.
        ShaderValue Clamp(ShaderValue value, float low, float high);
        /// Emits linear interpolation between floating-point values.
        ///
        /// @param a Value at weight zero.
        /// @param b Value at weight one.
        /// @param weight Scalar or per-component interpolation factor.
        /// @return Interpolated value at the widest operand's width.
        ShaderValue Mix(ShaderValue a, ShaderValue b, ShaderValue weight);
        /// Emits a unary GLSL.std.450 instruction that preserves type and width.
        ///
        /// @param instruction Operation accepting the supplied type.
        /// @param value Only operand.
        /// @return Instruction result with the operand type.
        ShaderValue Extended(GLSLstd450 instruction, ShaderValue value);
        /// Rounds each component toward negative infinity.
        ///
        /// @param value Floating-point scalar or vector.
        /// @return Greatest integral values no larger than the input components.
        ShaderValue Floor(ShaderValue value);
        /// Takes the magnitude of each component.
        ///
        /// @param value Floating-point scalar or vector.
        /// @return Nonnegative component magnitudes.
        ShaderValue Absolute(ShaderValue value);
        /// Raises two to each supplied exponent.
        ///
        /// @param value Floating-point scalar or vector.
        /// @return Base-two exponentials.
        ShaderValue Exp2(ShaderValue value);
        /// Computes a base-two logarithm for each positive component.
        ///
        /// @param value Floating-point scalar or vector.
        /// @return Component logarithms.
        ShaderValue Log2(ShaderValue value);
        /// Takes the principal square root of each nonnegative component.
        ///
        /// @param value Floating-point scalar or vector.
        /// @return Nonnegative component roots.
        ShaderValue SquareRoot(ShaderValue value);
        /// Rounds each component with GLSL.std.450 Round.
        ///
        /// @param value Floating-point scalar or vector.
        /// @return Nearest integral values in floating-point form.
        ShaderValue Round(ShaderValue value);
        /// Classifies each component by sign.
        ///
        /// @param value Floating-point scalar or vector.
        /// @return Minus one, zero or one for negative, zero or positive components.
        ShaderValue Sign(ShaderValue value);
        /// Emits GLSL smoothstep interpolation between two edges.
        ///
        /// @param low Lower edge.
        /// @param high Upper edge, greater than @p low.
        /// @param value Floating-point position relative to the edges.
        /// @return Cubic Hermite weight from zero to one per component.
        ShaderValue SmoothStep(ShaderValue low, ShaderValue high, ShaderValue value);
        /// Computes a fragment value's horizontal window-space derivative.
        ///
        /// @param value Floating-point scalar or vector.
        /// @return Rate of change along positive window x.
        ShaderValue DerivativeX(ShaderValue value);
        /// Computes a fragment value's vertical window-space derivative.
        ///
        /// @param value Floating-point scalar or vector.
        /// @return Rate of change along positive window y.
        ShaderValue DerivativeY(ShaderValue value);

        /// Tests matching components after widening scalar operands.
        ///
        /// @param opcode SPIR-V comparison appropriate for the operand types.
        /// @param a Left side of the comparison.
        /// @param b Right side of the comparison.
        /// @return Boolean per component of the wider operand.
        ShaderValue Compare(spv::Op opcode, ShaderValue a, ShaderValue b);
        /// Combines two predicates component by component.
        ///
        /// @param a First Boolean value.
        /// @param b Second Boolean value.
        /// @return True where both predicates hold.
        ShaderValue LogicalAnd(ShaderValue a, ShaderValue b);
        /// Combines two predicates component by component.
        ///
        /// @param a First Boolean value.
        /// @param b Second Boolean value.
        /// @return True where either predicate holds.
        ShaderValue LogicalOr(ShaderValue a, ShaderValue b);
        /// Inverts each Boolean component.
        ///
        /// @param a Scalar or vector predicate.
        /// @return Complement of the predicate.
        ShaderValue LogicalNot(ShaderValue a);
        /// Tests for invalid floating-point numbers.
        ///
        /// @param value Floating-point scalar or vector.
        /// @return Boolean per component indicating NaN.
        ShaderValue IsNaN(ShaderValue value);
        /// Tests for either sign of floating-point infinity.
        ///
        /// @param value Floating-point scalar or vector.
        /// @return Boolean per component indicating infinity.
        ShaderValue IsInfinite(ShaderValue value);
        /// Chooses between values without introducing a branch.
        ///
        /// @param condition Boolean scalar selecting the whole result or one predicate per lane.
        /// @param whenTrue Value selected where the condition holds.
        /// @param whenFalse Value selected elsewhere, of the same scalar kind.
        /// @return Selected components at the wider operand's width.
        ShaderValue Select(ShaderValue condition, ShaderValue whenTrue, ShaderValue whenFalse);
        /// Converts Boolean lanes to numeric weights.
        ///
        /// @param condition Scalar or vector predicate.
        /// @return One where true and zero where false, as floats.
        ShaderValue ToFloat(ShaderValue condition);

        /// Converts floating-point components to signed integers.
        ///
        /// @param value Floating-point scalar or vector.
        /// @return Signed values truncated toward zero.
        ShaderValue ConvertToInt(ShaderValue value);
        /// Converts integer components to floating point with their declared signedness.
        ///
        /// @param value Signed or unsigned integer value.
        /// @return Floating-point scalar or vector of the same width.
        ShaderValue ConvertToFloat(ShaderValue value);
        /// Reinterprets component bits without numeric conversion.
        ///
        /// @param value Source numeric value.
        /// @param kind Destination numeric kind of the same bit width.
        /// @return Value of the new kind and unchanged component count.
        ShaderValue Bitcast(ShaderValue value, ScalarKind kind);
        /// Emits a binary integer operation after matching operand widths.
        ///
        /// @param opcode SPIR-V binary integer opcode.
        /// @param a Left integer operand.
        /// @param b Right integer operand.
        /// @return Integer result of the left operand's kind.
        ShaderValue Integer(spv::Op opcode, ShaderValue a, ShaderValue b);

        /// Extracts a fixed field from each integer component.
        ///
        /// @param value Integer scalar or vector.
        /// @param bit Least significant bit of the field, counting from zero.
        /// @param length Number of bits within the 32-bit component.
        /// @return Field extended according to the source's signedness.
        ShaderValue Bits(ShaderValue value, std::uint32_t bit, std::uint32_t length);
        /// Extracts a field at a shader-computed position.
        ///
        /// @param value Integer scalar or vector.
        /// @param bit Shader integer selecting the least significant bit.
        /// @param length Number of bits within the 32-bit component.
        /// @return Field extended according to the source's signedness.
        ShaderValue Bits(ShaderValue value, ShaderValue bit, std::uint32_t length);
        /// Compares a one-bit extraction with one.
        ///
        /// @param value Unsigned integer value to test.
        /// @param bit Bit index from zero to 31.
        /// @return Boolean per component for the selected bit of an unsigned value.
        ShaderValue BitSet(ShaderValue value, std::uint32_t bit);
        /// Tests integer components against a literal.
        ///
        /// @param value Integer scalar or vector.
        /// @param number Literal interpreted with the operand's signedness.
        /// @return Boolean per component indicating equality.
        ShaderValue Equals(ShaderValue value, std::uint32_t number);

        /// Terminates the current fragment only when the predicate holds.
        ///
        /// @param condition Scalar Boolean discard predicate.
        void DiscardIf(ShaderValue condition);

        /// Emits a structured conditional with one branch.
        ///
        /// @note Values created in a branch stay there. Store any shared results through variables.
        /// @tparam Then Callable that emits the branch without arguments.
        /// @param condition Scalar Boolean predicate evaluated by the shader.
        /// @param then Invoked during translation to emit the true branch.
        template <typename Then>
        void IfThen(ShaderValue condition, Then&& then)
        {
            const ID body = builder.Reserve();
            const ID merge = BeginSelection(condition, body);
            builder.Block(body);
            then();
            EndSelection(merge);
        }

        /// Emits two alternatives that rejoin at a common merge block.
        ///
        /// @note Use variables to carry results out of either branch.
        /// @tparam Then Callable emitting the true branch.
        /// @tparam Else Callable emitting the false branch.
        /// @param condition Scalar Boolean predicate evaluated by the shader.
        /// @param then Invoked during translation for the true case.
        /// @param otherwise Invoked during translation for the false case.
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

        /// Emits a counted loop from zero to an exclusive signed bound.
        ///
        /// @note Values made inside the loop leave it through variables.
        /// @tparam Body Callable accepting a ShaderValue for the signed counter.
        /// @param count Scalar signed iteration count. Nonpositive counts skip the loop.
        /// @param body Invoked once during translation to emit the body using the counter.
        template <typename Body>
        void Loop(ShaderValue count, Body&& body)
        {
            const ID counter = Variable(ScalarKind::Int, 1, ConstantInt(0));
            const LoopBlocks blocks = BeginLoop(counter, count);
            body(Load(counter, ScalarKind::Int, 1));
            EndLoop(blocks, counter);
        }

        /// Ends main and declares its interface and required execution modes.
        ///
        /// @note Call once after emitting the shader.
        /// @return The complete SPIR-V module as 32-bit words.
        std::vector<std::uint32_t> Finish();

    private:
        /// Wraps a result ID without emitting another instruction.
        ///
        /// @param id Result ID in this module.
        /// @param kind Scalar kind of each component.
        /// @param components Component count, one for a scalar or two to four for a vector.
        /// @return Value carrying the supplied type information.
        ShaderValue Value(ID id, ScalarKind kind, std::uint32_t components) const noexcept
        {
            return { id, kind, components };
        }

        /// Gives both operands the larger width, broadcasting scalars.
        ///
        /// @param a First operand.
        /// @param b Second operand.
        /// @return Pair in original order with matching component counts.
        std::pair<ShaderValue, ShaderValue> Match(ShaderValue a, ShaderValue b);
        /// Emits a two-input instruction with a result matching the first operand's kind.
        ///
        /// @param opcode Operation preserving the left operand's type after widening.
        /// @param a Left operand.
        /// @param b Right operand.
        /// @return Result at the larger component count.
        ShaderValue Binary(spv::Op opcode, ShaderValue a, ShaderValue b);
        /// Adds a global input or output to the entry point list.
        ///
        /// @param storage Input or output storage class.
        /// @param kind Scalar kind of each component.
        /// @param components Component count, one for a scalar or two to four for a vector.
        /// @return Variable ID ready to decorate.
        ID InterfaceVariable(spv::StorageClass storage, ScalarKind kind, std::uint32_t components);

        /// Branch targets shared by the beginning and end of a structured loop.
        struct LoopBlocks
        {
            ID Header;   ///< Block testing the counter before each iteration.
            ID Continue; ///< Block incrementing the counter and returning to the header.
            ID Merge;    ///< First block after the loop.
        };

        /// Branches to the true block or directly to the reserved merge.
        ///
        /// @param condition Scalar Boolean predicate.
        /// @param body Reserved ID of the true branch.
        /// @return Merge ID to pass to EndSelection.
        ID BeginSelection(ShaderValue condition, ID body);
        /// Closes the current branch and opens the common continuation.
        ///
        /// @param merge Merge block reserved for this selection.
        void EndSelection(ID merge);
        /// Tests the counter against the exclusive bound and opens the loop body.
        ///
        /// @param counter Pointer to the initialized signed counter.
        /// @param count Signed iteration bound.
        /// @return Branch targets needed to finish the loop.
        LoopBlocks BeginLoop(ID counter, ShaderValue count);
        /// Emits the increment and back edge and resumes at the merge block.
        ///
        /// @param blocks Branch targets returned by BeginLoop.
        /// @param counter Pointer to the signed counter used by BeginLoop.
        void EndLoop(const LoopBlocks& blocks, ID counter);

        SPIRVBuilder builder;          ///< Owns the SPIR-V instructions and module-local identifiers.
        spv::ExecutionModel model;     ///< Shader stage recorded in the entry point.
        ID main = 0;                   ///< Open function that becomes the shader entry point.
        std::vector<ID> interface;     ///< Global input and output variables to list on the entry point.
        std::vector<ID> stridedArrays; ///< Array types already decorated with their std140 stride.
        /// The members' kinds of each uniform block with unsigned members.
        std::vector<std::pair<ID, std::vector<ScalarKind>>> blockKinds;
        /// Whether a fragment shader writes FragDepth, which its execution mode declares.
        bool replacesDepth = false;
    };
}
