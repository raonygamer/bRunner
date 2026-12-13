// General NV2A shaders, which interpret at run time what VertexShaderTranslator.cpp and
// FragmentShaderTranslator.cpp translate ahead. They follow those translators, and through
// them xemu's GLSL generator, hw/xbox/nv2a/pgraph/glsl/vsh-prog.c, vsh-ff.c, vsh.c and
// psh.c:
//   Copyright (c) 2012 espes
//   Copyright (c) 2013 espes
//   Copyright (c) 2014 Jannik Vogel
//   Copyright (c) 2015 Jannik Vogel
//   Copyright (c) 2025 Matt Borgerson
//   Based on Cxbx, VertexShader.cpp and PixelShader.cpp, Copyright (c) 2004 Aaron Robinson
//   and Kingofc, and Dxbx, uPushBuffer.pas, Copyright (c) 2007 Shadow_tj and PatrickvL.
//   Licensed under the GNU General Public License, version 2 or (at your option) 3.
// bRunner is distributed under the GNU General Public License, version 3.

#include <runner/shader/nv2a/GeneralShaders.hpp>

#include <runner/shader/spirv/ShaderWriter.hpp>

#include <algorithm>
#include <limits>

namespace runner::shader::nv2a
{
    /// Builds fallback shaders that interpret NV2A state supplied in uniforms.
    namespace
    {
        /// Module-local identifier for a shader variable or resource.
        using ID = ShaderWriter::ID;

        /// Component kind for coordinates, colors and arithmetic registers.
        constexpr ScalarKind Float = ScalarKind::Float;
        /// Component kind for encoded instructions and bit fields.
        constexpr ScalarKind UInt = ScalarKind::UInt;

        /// Emits register access, comparisons and literals common to both general shaders.
        class GeneralWriter
        {
        protected:
            /// Opens a SPIR-V entry point for the fallback shader.
            ///
            /// @param model Stage in which the interpreter will run.
            explicit GeneralWriter(spv::ExecutionModel model) :
                writer(model)
            {
            }

            /// Provides an initial value for empty registers.
            ///
            /// @return Float vector with four zero lanes.
            ShaderValue Zero4()
            {
                return writer.Constant({ 0.0f, 0.0f, 0.0f, 0.0f });
            }

            /// Emits an unsigned literal for indices and bit fields.
            ///
            /// @param value 32-bit word to encode.
            /// @return Unsigned scalar in the module.
            ShaderValue U(std::uint32_t value)
            {
                return writer.ConstantUInt(value);
            }

            /// Emits a signed literal for counters and address arithmetic.
            ///
            /// @param value Integer to encode.
            /// @return Signed scalar in the module.
            ShaderValue I(std::int32_t value)
            {
                return writer.ConstantInt(value);
            }

            /// Tests an integer against a constant.
            ///
            /// @param value Shader value to test.
            /// @param number Constant interpreted with the same signedness.
            /// @return True where the operands differ.
            ShaderValue NotEquals(ShaderValue value, std::uint32_t number)
            {
                return writer.LogicalNot(writer.Equals(value, number));
            }

            /// Tests an unsigned field against an inclusive upper bound.
            ///
            /// @param value Unsigned shader value.
            /// @param number Maximum accepted value.
            /// @return True where the field does not exceed the bound.
            ShaderValue LessEqual(ShaderValue value, std::uint32_t number)
            {
                return writer.Compare(spv::Op::OpULessThanEqual, value, U(number));
            }

            /// Combines tests into one conjunction.
            ///
            /// @param conditions Nonempty list of Boolean shader expressions.
            /// @return Predicate true where every input holds.
            ShaderValue All(std::initializer_list<ShaderValue> conditions)
            {
                ShaderValue result = *conditions.begin();
                for (auto it = conditions.begin() + 1; it != conditions.end(); ++it)
                {
                    result = writer.LogicalAnd(result, *it);
                }
                return result;
            }

            /// Combines tests into one disjunction.
            ///
            /// @param conditions Nonempty list of Boolean shader expressions.
            /// @return Predicate true where at least one input holds.
            ShaderValue Any(std::initializer_list<ShaderValue> conditions)
            {
                ShaderValue result = *conditions.begin();
                for (auto it = conditions.begin() + 1; it != conditions.end(); ++it)
                {
                    result = writer.LogicalOr(result, *it);
                }
                return result;
            }

            /// Reads a shader register.
            ///
            /// @param pointer Pointer to a float vec4.
            /// @return Current four floating-point components.
            ShaderValue Load4(ID pointer)
            {
                return writer.Load(pointer, Float, 4);
            }

            /// Reads a fixed register slot.
            ///
            /// @param array Pointer to a local vec4 array.
            /// @param index Constant index in the array.
            /// @return Four floats in the selected element.
            ShaderValue At(ID array, std::uint32_t index)
            {
                return Load4(writer.Element(array, U(index)));
            }

            /// Reads a register selected by the shader.
            ///
            /// @param array Pointer to a local vec4 array.
            /// @param index Integer expression in the array's index range.
            /// @return Four floats in the selected element.
            ShaderValue At(ID array, ShaderValue index)
            {
                return Load4(writer.Element(array, index));
            }

            /// Updates the lanes selected by a runtime write mask, preserving the others.
            ///
            /// @param pointer Pointer to the destination float vec4.
            /// @param value New register contents, widened to four lanes.
            /// @param mask Computed mask, with x in bit 3 and w in bit 0.
            void StoreMasked(ID pointer, ShaderValue value, ShaderValue mask)
            {
                value = writer.Resize(value, 4);
                const ShaderValue old = Load4(pointer);
                std::array<ShaderValue, 4> lanes;
                for (std::uint32_t lane = 0; lane < 4; lane++)
                {
                    lanes[lane] = writer.Select(writer.BitSet(mask, 3 - lane), writer.Component(value, lane), writer.Component(old, lane));
                }
                writer.Store(pointer, writer.Compose(lanes));
            }

            ShaderWriter writer; ///< Builds the current stage's module and owns the emitted IDs.
        };

        /// Generates a vertex shader that interprets the state specialized by VertexTranslator.
        class GeneralVertexWriter : GeneralWriter
        {
        public:
            /// Starts a general vertex module and copies its interface requirements.
            ///
            /// @param shaderVariant Color interpolation matching the fragment variant.
            explicit GeneralVertexWriter(const GeneralVertexVariant& shaderVariant) :
                GeneralWriter(spv::ExecutionModel::Vertex),
                variant(shaderVariant)
            {
            }

            /// Reads the appended vertex uniforms and emits both program and fixed-function paths.
            ///
            /// @return Completed SPIR-V vertex module in word order.
            std::vector<std::uint32_t> Write()
            {
                constexpr std::array<std::uint32_t, 6> Lengths = { ConstantRegisters, AttributeCount, 1, 1, 1, VertexProgramSlots };
                constexpr std::array<ScalarKind, 6> Kinds = { Float, Float, Float, Float, UInt, UInt };
                block = writer.UniformBlock(UniformSet, VertexConstantsBinding, Lengths, Kinds, "GeneralVertexConstants");
                const ShaderValue flags = writer.Member(block, 4, 0u);
                const ShaderValue bits = writer.Component(flags, 0);
                arrayInputs = writer.Component(flags, 1);
                count = writer.Bitcast(writer.Component(flags, 2), ScalarKind::Int);
                decode = writer.Component(flags, 3);
                program = writer.BitSet(bits, 0);
                fog = writer.Bits(bits, 4, 4);
                fogFrom = writer.Bits(bits, 8, 4);
                textureMatrices = writer.Bits(bits, 12, 4);
                DeclareInputs();
                DeclareRegisters();
                writer.IfElse(program, [&]
                {
                    Program();
                }, [&]
                {
                    FixedFunction();
                });
                WriteOutputs();
                return writer.Finish();
            }

        private:
            static constexpr std::uint32_t Position = 12; ///< Slot shared by the position output and R12.
            /// Base index added to each output address except oPos, which shares Position with R12.
            static constexpr std::uint32_t Outputs = 16;
            /// Number of vec4 slots reserved for temporary and output registers.
            static constexpr std::uint32_t Registers = 32;

            /// Reads a fixed slot from the transform constants.
            ///
            /// @param index Index in the uniform register bank.
            /// @return Four components of the transform row.
            ShaderValue ConstantRegister(std::uint32_t index)
            {
                return writer.Member(block, 0, index);
            }

            /// Loads a decoded attribute from the local input array.
            ///
            /// @param attribute Attribute number.
            /// @return Value selected from vertex input or inline constants.
            ShaderValue Input(std::uint32_t attribute)
            {
                return At(inputs, attribute);
            }

            /// Reads a vertex output, accounting for the R12 position alias.
            ///
            /// @param outputAddress NV2A output address.
            /// @return Four components stored by the current vertex path.
            ShaderValue Output(std::uint32_t outputAddress)
            {
                return At(registers, outputAddress == 0 ? Position : Outputs + outputAddress);
            }

            /// Decodes the fetched attributes and selects their inline replacements using the per-draw mask.
            void DeclareInputs()
            {
                inputs = writer.ArrayVariable(AttributeCount, writer.Constant({ 0.0f, 0.0f, 0.0f, 1.0f }));
                for (std::uint32_t attribute = 0; attribute < AttributeCount; attribute++)
                {
                    const ShaderValue raw = writer.Load(writer.Input(Float, 4, attribute), Float, 4);
                    const ShaderValue decodeMode = writer.Bits(decode, attribute * 2, 2);
                    const ShaderValue packed = Unpack(writer.Bitcast(writer.Component(raw, 0), UInt));
                    const ShaderValue forced = writer.Compose({ writer.Swizzle(raw, { 0, 1, 2 }), writer.Constant(1.0f) });
                    const ShaderValue decoded = writer.Select(writer.Equals(decodeMode, static_cast<std::uint32_t>(AttributeDecode::Packed)), packed, writer.Select(writer.Equals(decodeMode, static_cast<std::uint32_t>(AttributeDecode::ForceW1)), forced, raw));
                    const ShaderValue value = writer.Select(writer.BitSet(arrayInputs, attribute), decoded, writer.Member(block, 1, attribute));
                    writer.Store(writer.Element(inputs, U(attribute)), value);
                }
            }

            /// Converts packed 11:11:10 data as in VertexTranslator::Unpack.
            ///
            /// @param packed Raw bits of the first attribute lane.
            /// @return Signed normalized xyz components with w set to one.
            ShaderValue Unpack(ShaderValue packed)
            {
                const ShaderValue bits = writer.Bitcast(packed, ScalarKind::Int);
                auto field = [&](std::int32_t left, std::int32_t right)
                {
                    const ShaderValue shifted = left ? writer.Integer(spv::Op::OpShiftLeftLogical, bits, I(left)) : bits;
                    return writer.ConvertToFloat(writer.Integer(spv::Op::OpShiftRightArithmetic, shifted, I(right)));
                };
                const ShaderValue integers = writer.Compose({ field(21, 21), field(10, 21), field(0, 22) });
                const ShaderValue normalized = writer.Maximum(writer.Divide(integers, writer.Constant({ 1023.0f, 1023.0f, 511.0f })), writer.Constant(-1.0f));
                return writer.Compose({ normalized, writer.Constant(1.0f) });
            }

            /// Initializes local storage to the same defaults as VertexTranslator::DeclareRegisters.
            void DeclareRegisters()
            {
                registers = writer.ArrayVariable(Registers, Zero4());
                const ShaderValue opaque = writer.Constant({ 0.0f, 0.0f, 0.0f, 1.0f });
                for (const std::uint32_t outputAddress : { 3u, 7u, 9u, 10u, 11u, 12u })
                {
                    writer.Store(writer.Element(registers, U(Outputs + outputAddress)), opaque);
                }
                writer.Store(writer.Element(registers, U(Outputs + 6)), writer.Constant({ 1.0f, 1.0f, 1.0f, 1.0f }));
                address = writer.Variable(ScalarKind::Int, 1, I(0));
            }

            /// Maps R12 to oPos and wraps other temporary numbers into the first twelve slots.
            ///
            /// @param index Encoded temporary number.
            /// @return Index in the combined register array.
            ShaderValue TemporaryIndex(ShaderValue index)
            {
                return writer.Select(writer.Equals(index, 12), U(Position), writer.Integer(spv::Op::OpUMod, index, U(12)));
            }

            /// Decodes and reads one operand as in VertexTranslator::Source, including relative constants and
            /// scalar swizzles.
            ///
            /// @param words Four instruction words from the vertex uniform block.
            /// @param which Operand A, B or C numbered from zero.
            /// @param ilu Runtime ILU opcode determining whether operand C uses only x.
            /// @return Selected vector after swizzling and optional negation.
            ShaderValue Source(const std::array<ShaderValue, 4>& words, std::uint32_t which, ShaderValue ilu)
            {
                ShaderValue negate;
                std::array<ShaderValue, 4> swizzle;
                ShaderValue reg;
                ShaderValue mux;
                switch (which)
                {
                case 0:
                    negate = writer.BitSet(words[1], 8);
                    swizzle = { writer.Bits(words[1], 6, 2), writer.Bits(words[1], 4, 2), writer.Bits(words[1], 2, 2), writer.Bits(words[1], 0, 2) };
                    reg = writer.Bits(words[2], 28, 4);
                    mux = writer.Bits(words[2], 26, 2);
                    break;
                case 1:
                    negate = writer.BitSet(words[2], 25);
                    swizzle = { writer.Bits(words[2], 23, 2), writer.Bits(words[2], 21, 2), writer.Bits(words[2], 19, 2), writer.Bits(words[2], 17, 2) };
                    reg = writer.Bits(words[2], 13, 4);
                    mux = writer.Bits(words[2], 11, 2);
                    break;
                default: {
                    negate = writer.BitSet(words[2], 10);
                    swizzle = { writer.Bits(words[2], 8, 2), writer.Bits(words[2], 6, 2), writer.Bits(words[2], 4, 2), writer.Bits(words[2], 2, 2) };
                    reg = writer.Integer(spv::Op::OpBitwiseOr, writer.Integer(spv::Op::OpShiftLeftLogical, writer.Bits(words[2], 0, 2), U(2)), writer.Bits(words[3], 30, 2));
                    mux = writer.Bits(words[3], 28, 2);
                    // The scalar ILU operations read x alone.
                    const ShaderValue scalar = writer.LogicalAnd(writer.Compare(spv::Op::OpUGreaterThanEqual, ilu, U(2)), LessEqual(ilu, 6));
                    for (std::uint32_t lane = 1; lane < 4; lane++)
                    {
                        swizzle[lane] = writer.Select(scalar, swizzle[0], swizzle[lane]);
                    }
                    break;
                }
                }
                const ShaderValue temporary = At(registers, TemporaryIndex(reg));
                const ShaderValue attribute = At(inputs, writer.Bits(words[1], 9, 4));
                const ShaderValue constant = writer.Bitcast(writer.Bits(words[1], 13, 8), ScalarKind::Int);
                const ShaderValue relativeAddress = writer.Add(writer.Load(address, ScalarKind::Int, 1), constant);
                const ID clampedID = writer.GetBuilder().GLSL(writer.Type(ScalarKind::Int), GLSLstd450SClamp, { relativeAddress.ID, I(0).ID, I(ConstantRegisters - 1).ID });
                const ShaderValue clamped{ clampedID, ScalarKind::Int, 1 };
                const ShaderValue absolute = writer.Integer(spv::Op::OpSMod, constant, I(ConstantRegisters));
                const ShaderValue index = writer.Select(writer.BitSet(words[3], 1), clamped, absolute);
                const ShaderValue constantValue = writer.Member(block, 0, index);
                const ShaderValue base = writer.Select(writer.Equals(mux, 1), temporary, writer.Select(writer.Equals(mux, 2), attribute, writer.Select(writer.Equals(mux, 3), constantValue, Zero4())));
                const ShaderValue swizzled = writer.Compose({ writer.ComponentAt(base, swizzle[0]), writer.ComponentAt(base, swizzle[1]), writer.ComponentAt(base, swizzle[2]), writer.ComponentAt(base, swizzle[3]) });
                return writer.Select(negate, writer.Negate(swizzled), swizzled);
            }

            /// Applies NV2A multiplication where a zero factor takes precedence over infinity and NaN.
            ///
            /// @param a First vector factor.
            /// @param b Second vector factor.
            /// @return Product with zero in every lane having a zero factor.
            ShaderValue MultiplyGuarded(ShaderValue a, ShaderValue b)
            {
                const ShaderValue zero = Zero4();
                const ShaderValue eitherZero = writer.LogicalOr(writer.Compare(spv::Op::OpFOrdEqual, a, zero), writer.Compare(spv::Op::OpFOrdEqual, b, zero));
                return writer.Select(eitherZero, zero, writer.Multiply(a, b));
            }

            /// Restricts nonzero magnitude between two to the powers of minus 64 and 64.
            ///
            /// @param v Value to restrict.
            /// @return Bounded result retaining the input sign.
            ShaderValue ClampMagnitude(ShaderValue v)
            {
                const ShaderValue magnitude = writer.Clamp(writer.Absolute(v), 5.42101e-20f, 1.84467e+19f);
                return writer.Multiply(writer.Extended(GLSLstd450FSign, v), magnitude);
            }

            /// Emits the runtime selection of vector operations corresponding to VertexTranslator::MACResult.
            ///
            /// @param result Pointer to the zero-initialized result vector.
            /// @param op MAC opcode from the instruction.
            /// @param a Decoded operand A.
            /// @param b Decoded operand B.
            /// @param c Decoded operand C.
            void MACResult(ID result, ShaderValue op, ShaderValue a, ShaderValue b, ShaderValue c)
            {
                const auto when = [&](std::initializer_list<std::uint32_t> ops, auto&& value)
                {
                    ShaderValue condition = writer.ConstantBool(false);
                    for (const std::uint32_t number : ops)
                    {
                        condition = writer.LogicalOr(condition, writer.Equals(op, number));
                    }
                    writer.IfThen(condition, [&]
                    {
                        writer.Store(result, value());
                    });
                };
                when({ 1, 13 }, [&]
                {
                    return a;
                });
                when({ 2 }, [&]
                {
                    return MultiplyGuarded(a, b);
                });
                when({ 3 }, [&]
                {
                    return writer.Add(a, c);
                });
                when({ 4 }, [&]
                {
                    return writer.Add(MultiplyGuarded(a, b), c);
                });
                when({ 5 }, [&]
                {
                    return writer.Splat(writer.Dot(writer.Swizzle(a, { 0, 1, 2 }), writer.Swizzle(b, { 0, 1, 2 })), 4);
                });
                when({ 6 }, [&]
                {
                    return writer.Splat(writer.Dot(writer.Compose({ writer.Swizzle(a, { 0, 1, 2 }), writer.Constant(1.0f) }), b), 4);
                });
                when({ 7 }, [&]
                {
                    return writer.Splat(writer.Dot(a, b), 4);
                });
                when({ 8 }, [&]
                {
                    return writer.Compose({ writer.Constant(1.0f), writer.Multiply(writer.Component(a, 1), writer.Component(b, 1)), writer.Component(a, 2), writer.Component(b, 3) });
                });
                when({ 9 }, [&]
                {
                    return writer.Minimum(a, b);
                });
                when({ 10 }, [&]
                {
                    return writer.Maximum(a, b);
                });
                when({ 11 }, [&]
                {
                    return writer.ToFloat(writer.Compare(spv::Op::OpFOrdLessThan, a, b));
                });
                when({ 12 }, [&]
                {
                    return writer.ToFloat(writer.Compare(spv::Op::OpFOrdGreaterThanEqual, a, b));
                });
            }

            /// Emits the runtime selection of special operations corresponding to VertexTranslator::ILUResult.
            ///
            /// @param result Pointer to the zero-initialized result vector.
            /// @param op ILU opcode from the instruction.
            /// @param c Decoded operand C.
            void ILUResult(ID result, ShaderValue op, ShaderValue c)
            {
                const ShaderValue x = writer.Component(c, 0);
                const ShaderValue infinity = writer.Constant(std::numeric_limits<float>::infinity());
                const auto when = [&](std::uint32_t number, auto&& value)
                {
                    writer.IfThen(writer.Equals(op, number), [&]
                    {
                        writer.Store(result, value());
                    });
                };
                when(1, [&]
                {
                    return c;
                });
                when(2, [&]
                {
                    return writer.Splat(writer.Divide(writer.Constant(1.0f), x), 4);
                });
                when(3, [&]
                {
                    return writer.Splat(ClampMagnitude(writer.Divide(writer.Constant(1.0f), x)), 4);
                });
                when(4, [&]
                {
                    return writer.Splat(writer.Select(writer.Compare(spv::Op::OpFOrdEqual, x, writer.Constant(0.0f)), infinity, writer.Extended(GLSLstd450InverseSqrt, writer.Absolute(x))), 4);
                });
                when(5, [&]
                {
                    const ShaderValue whole = writer.Floor(x);
                    return writer.Compose({ writer.Exp2(whole), writer.Subtract(x, whole), writer.Exp2(x), writer.Constant(1.0f) });
                });
                when(6, [&]
                {
                    const ShaderValue magnitude = writer.Absolute(x);
                    const ShaderValue logarithm = writer.Log2(magnitude);
                    const ShaderValue exponent = writer.Floor(logarithm);
                    const ShaderValue value = writer.Compose({ exponent, writer.Divide(magnitude, writer.Exp2(exponent)), logarithm, writer.Constant(1.0f) });
                    const ShaderValue zeroValue = writer.Compose({ writer.Negate(infinity), writer.Constant(1.0f), writer.Negate(infinity), writer.Constant(1.0f) });
                    return writer.Select(writer.Compare(spv::Op::OpFOrdEqual, magnitude, writer.Constant(0.0f)), zeroValue, value);
                });
                when(7, [&]
                {
                    constexpr float Cap = 127.99609375f;
                    const ShaderValue diffuse = writer.Maximum(writer.Component(c, 0), writer.Constant(0.0f));
                    const ShaderValue power = writer.Clamp(writer.Component(c, 3), -Cap, Cap);
                    const ShaderValue specular = writer.Exp2(writer.Multiply(power, writer.Log2(writer.Maximum(writer.Component(c, 1), writer.Constant(0.0f)))));
                    const ShaderValue lit = writer.Select(writer.Compare(spv::Op::OpFOrdGreaterThan, diffuse, writer.Constant(0.0f)), specular, writer.Constant(0.0f));
                    return writer.Compose({ writer.Constant(1.0f), diffuse, lit, writer.Constant(1.0f) });
                });
            }

            /// Interprets the active slots in order as in VertexTranslator::Program.
            ///
            /// @note The supplied count must already end at the program's final instruction.
            void Program()
            {
                writer.Loop(count, [&](ShaderValue index)
                {
                    const ShaderValue instruction = writer.Member(block, 5, index);
                    const std::array<ShaderValue, 4> words{ writer.Component(instruction, 0), writer.Component(instruction, 1), writer.Component(instruction, 2), writer.Component(instruction, 3) };
                    const ShaderValue mac = writer.Bits(words[1], 21, 4);
                    const ShaderValue ilu = writer.Bits(words[1], 25, 3);
                    writer.IfThen(writer.LogicalOr(NotEquals(mac, 0), NotEquals(ilu, 0)), [&]
                    {
                        Execute(words, mac, ilu);
                    });
                });
            }

            /// Applies the paired writes of VertexTranslator::Instruction after both operations have read their
            /// inputs.
            ///
            /// @param words Four instruction words loaded from the uniform block.
            /// @param mac Vector opcode, zero when idle.
            /// @param ilu Parallel ILU opcode, zero when idle.
            void Execute(const std::array<ShaderValue, 4>& words, ShaderValue mac, ShaderValue ilu)
            {
                const ShaderValue a = Source(words, 0, ilu);
                const ShaderValue b = Source(words, 1, ilu);
                const ShaderValue c = Source(words, 2, ilu);
                const ID macVariable = writer.Variable(Float, 4, Zero4());
                const ID iluVariable = writer.Variable(Float, 4, Zero4());
                MACResult(macVariable, mac, a, b, c);
                ILUResult(iluVariable, ilu, c);
                const ShaderValue macValue = Load4(macVariable);
                const ShaderValue iluValue = Load4(iluVariable);
                const ShaderValue target = writer.Bits(words[3], 20, 4);
                const ShaderValue macActive = NotEquals(mac, 0);
                const ShaderValue iluActive = NotEquals(ilu, 0);
                const ShaderValue addressLoad = writer.Equals(mac, 13);
                writer.IfThen(addressLoad, [&]
                {
                    const ShaderValue rounded = writer.Floor(writer.Add(writer.Component(macValue, 0), writer.Constant(0.001f)));
                    writer.Store(address, writer.ConvertToInt(rounded));
                });
                // Paired with an ILU operation, the MAC's writes to R1 are lost.
                const ShaderValue macMask = writer.Select(writer.LogicalAnd(iluActive, writer.Equals(target, 1)), U(0), writer.Bits(words[3], 24, 4));
                writer.IfThen(All({ macActive, writer.LogicalNot(addressLoad), LessEqual(target, 12) }), [&]
                {
                    StoreMasked(writer.Element(registers, TemporaryIndex(target)), macValue, macMask);
                });
                // Paired with a MAC operation, the ILU writes R1.
                const ShaderValue iluTarget = writer.Select(macActive, U(1), target);
                writer.IfThen(writer.LogicalAnd(iluActive, LessEqual(iluTarget, 12)), [&]
                {
                    StoreMasked(writer.Element(registers, TemporaryIndex(iluTarget)), iluValue, writer.Bits(words[3], 16, 4));
                });
                const ShaderValue mask = writer.Bits(words[3], 12, 4);
                const ShaderValue fromILU = writer.BitSet(words[3], 2);
                const ShaderValue written = writer.LogicalOr(writer.LogicalAnd(fromILU, iluActive), All({ writer.LogicalNot(fromILU), macActive, writer.LogicalNot(addressLoad) }));
                const ShaderValue outputAddress = writer.Bits(words[3], 3, 4);
                const ShaderValue known = writer.LogicalOr(writer.Equals(outputAddress, 0), writer.LogicalAnd(writer.Compare(spv::Op::OpUGreaterThanEqual, outputAddress, U(3)), LessEqual(outputAddress, 12)));
                writer.IfThen(All({ NotEquals(mask, 0), writer.BitSet(words[3], 11), written, known }), [&]
                {
                    // oFog takes one lane per mask bit, from x.
                    const ShaderValue laneCount{ writer.GetBuilder().Op(spv::Op::OpBitCount, writer.Type(UInt), { mask.ID }), UInt, 1 };
                    const ShaderValue fogLanes = writer.Integer(spv::Op::OpBitwiseAnd, writer.Integer(spv::Op::OpShiftLeftLogical, U(0xF), writer.Subtract(U(4), laneCount)), U(0xF));
                    const ShaderValue lanes = writer.Select(writer.Equals(outputAddress, 5), fogLanes, mask);
                    const ShaderValue slot = writer.Select(writer.Equals(outputAddress, 0), U(Position), writer.Add(outputAddress, U(Outputs)));
                    StoreMasked(writer.Element(registers, slot), writer.Select(fromILU, iluValue, macValue), lanes);
                });
            }

            /// Applies four consecutive rows of the transform constant bank.
            ///
            /// @param vector Vector to transform.
            /// @param firstRow First row of the matrix.
            /// @return Vector of dot products in row order.
            ShaderValue Transform(ShaderValue vector, std::uint32_t firstRow)
            {
                return writer.Compose({ writer.Dot(vector, ConstantRegister(firstRow)), writer.Dot(vector, ConstantRegister(firstRow + 1)), writer.Dot(vector, ConstantRegister(firstRow + 2)), writer.Dot(vector, ConstantRegister(firstRow + 3)) });
            }

            /// Writes a fixed-function result, accounting for the position alias.
            ///
            /// @param outputAddress NV2A output register address.
            /// @param value Four-component register value.
            void SetOutput(std::uint32_t outputAddress, ShaderValue value)
            {
                writer.Store(writer.Element(registers, U(outputAddress == 0 ? Position : Outputs + outputAddress)), value);
            }

            /// Reproduces VertexTranslator::FixedFunction using uniform selectors for texture matrices and fog
            /// distance.
            void FixedFunction()
            {
                const ShaderValue position = Input(0);
                SetOutput(0, Transform(position, transform::CompositeMatrix));
                SetOutput(3, Input(3));
                SetOutput(4, Input(4));
                SetOutput(7, Input(3));
                SetOutput(8, Input(4));
                for (std::uint32_t stage = 0; stage < TextureStages; stage++)
                {
                    const ShaderValue coordinates = Input(9 + stage);
                    SetOutput(9 + stage, writer.Select(writer.BitSet(textureMatrices, stage), Transform(coordinates, transform::TextureMatrix + stage * 8), coordinates));
                }
                writer.IfThen(NotEquals(fog, static_cast<std::uint32_t>(FogFunction::None)), [&]
                {
                    const ShaderValue eye = Transform(position, transform::ModelViewMatrix);
                    const ShaderValue direction = writer.Swizzle(eye, { 0, 1, 2 });
                    const ShaderValue radial = writer.Extended(GLSLstd450Sqrt, writer.Dot(direction, direction));
                    const ShaderValue plane = ConstantRegister(transform::FogPlane);
                    const ShaderValue planar = writer.Add(writer.Dot(writer.Swizzle(plane, { 0, 1, 2 }), direction), writer.Component(plane, 3));
                    const auto from = [&](FogSource source)
                    {
                        return writer.Equals(fogFrom, static_cast<std::uint32_t>(source));
                    };
                    ShaderValue distance = writer.Component(Input(4), 3);
                    distance = writer.Select(from(FogSource::FogCoordinate), writer.Component(Input(5), 0), distance);
                    distance = writer.Select(from(FogSource::Radial), radial, distance);
                    distance = writer.Select(from(FogSource::Planar), planar, distance);
                    distance = writer.Select(from(FogSource::AbsolutePlanar), writer.Absolute(planar), distance);
                    SetOutput(5, writer.Splat(distance, 4));
                });
            }

            /// Selects the fog curve and exceptional-value limits of VertexTranslator::FogFactor.
            ///
            /// @return Fog factor before fragment clamping, one when fog is disabled.
            ShaderValue FogFactor()
            {
                const auto is = [&](FogFunction function)
                {
                    return writer.Equals(fog, static_cast<std::uint32_t>(function));
                };
                const ShaderValue distance = writer.Component(Output(5), 0);
                const ShaderValue parameters = writer.Member(block, 3, 0u);
                const ShaderValue bias = writer.Component(parameters, 0);
                const ShaderValue scale = writer.Component(parameters, 1);
                const ShaderValue linear = writer.Subtract(writer.Add(bias, writer.Multiply(distance, scale)), writer.Constant(1.0f));
                const ShaderValue exponential = writer.Subtract(writer.Add(bias, writer.Exp2(writer.Multiply(writer.Multiply(distance, scale), writer.Constant(16.0f)))), writer.Constant(1.5f));
                const ShaderValue scaled = writer.Multiply(distance, scale);
                const ShaderValue squared = writer.Subtract(writer.Add(bias, writer.Exp2(writer.Multiply(writer.Negate(writer.Multiply(scaled, scaled)), writer.Constant(32.0f)))), writer.Constant(1.5f));
                const ShaderValue isLinear = writer.LogicalOr(is(FogFunction::Linear), is(FogFunction::LinearAbsolute));
                const ShaderValue isExponential = writer.LogicalOr(is(FogFunction::Exponential), is(FogFunction::ExponentialAbsolute));
                ShaderValue factor = writer.Select(isLinear, linear, writer.Select(isExponential, exponential, squared));
                const ShaderValue absolute = Any({ is(FogFunction::LinearAbsolute), is(FogFunction::ExponentialAbsolute), is(FogFunction::ExponentialSquaredAbsolute) });
                factor = writer.Select(absolute, writer.Absolute(factor), factor);
                const ShaderValue limit = writer.Select(writer.LogicalOr(isLinear, is(FogFunction::Exponential)), writer.Constant(1.0f), writer.Constant(0.0f));
                factor = writer.Select(writer.IsNaN(factor), limit, factor);
                factor = writer.Clamp(factor, -std::numeric_limits<float>::max(), std::numeric_limits<float>::max());
                factor = writer.Select(writer.IsInfinite(distance), limit, factor);
                return writer.Select(is(FogFunction::None), writer.Constant(1.0f), factor);
            }

            /// Applies the screen and depth conversion of VertexTranslator::ClipPosition for the active transform
            /// path.
            ///
            /// @return Homogeneous clip position.
            ShaderValue ClipPosition()
            {
                const ShaderValue position = Output(0);
                const ShaderValue surface = writer.Member(block, 2, 0u);
                ShaderValue clipW = writer.Component(position, 3);
                clipW = writer.Select(writer.Compare(spv::Op::OpFOrdEqual, clipW, writer.Constant(0.0f)), writer.Constant(1.0f), ClampMagnitude(clipW));
                const ShaderValue screenXY = writer.Swizzle(position, { 0, 1 });
                const ShaderValue depthZ = writer.Component(position, 2);
                const ShaderValue offset = writer.Swizzle(ConstantRegister(transform::ViewportOffset), { 0, 1 });
                const ShaderValue screen = writer.Select(program, screenXY, writer.Add(writer.Divide(screenXY, clipW), offset));
                const ShaderValue depth = writer.Select(program, writer.Multiply(depthZ, clipW), depthZ);
                const ShaderValue size = writer.Swizzle(surface, { 0, 1 });
                const ShaderValue normalized = writer.Subtract(writer.Divide(writer.Multiply(screen, writer.Constant(2.0f)), size), writer.Constant(1.0f));
                const ShaderValue clipXY = writer.Multiply(normalized, clipW);
                const ShaderValue clipZ = writer.Multiply(depth, writer.Component(surface, 2));
                return writer.Compose({ clipXY, clipZ, clipW });
            }

            /// Publishes position, unit point size, clamped colors, coordinates and fog as in
            /// VertexTranslator::WriteOutputs.
            void WriteOutputs()
            {
                const ShaderValue fogAmount = FogFactor();
                writer.Store(writer.BuiltInOutput(spv::BuiltIn::Position, Float, 4), ClipPosition());
                writer.Store(writer.BuiltInOutput(spv::BuiltIn::PointSize, Float, 1), writer.Constant(1.0f));
                const bool flat = variant.FlatShading;
                const auto color = [&](std::uint32_t outputAddress, std::uint32_t location)
                {
                    writer.Store(writer.Output(Float, 4, location, flat), writer.Clamp(Output(outputAddress), 0.0f, 1.0f));
                };
                color(3, DiffuseVarying);
                color(4, SpecularVarying);
                color(7, BackDiffuseVarying);
                color(8, BackSpecularVarying);
                for (std::uint32_t stage = 0; stage < TextureStages; stage++)
                {
                    writer.Store(writer.Output(Float, 4, FirstTextureVarying + stage), Output(9 + stage));
                }
                writer.Store(writer.Output(Float, 4, FogVarying), writer.Splat(fogAmount, 4));
            }

            GeneralVertexVariant variant; ///< Interpolation mode fixed when building this vertex module.
            ID block = 0;                 ///< Uniform block containing VertexConstants followed by GeneralVertexData.
            ShaderValue arrayInputs;      ///< Mask choosing vertex arrays over inline values.
            ShaderValue count;            ///< Signed upper bound of the instruction loop.
            ShaderValue decode;           ///< Two bits of input conversion mode per attribute.
            ShaderValue program;          ///< Predicate selecting microcode over fixed-function processing.
            ShaderValue fog;              ///< Fog curve selected for this draw.
            ShaderValue fogFrom;          ///< Source of the fixed-function fog distance.
            ShaderValue textureMatrices;  ///< Stages whose coordinates require their texture transform.
            ID inputs = 0;                ///< Local array of decoded vertex input values.
            ID registers = 0;             ///< Shared storage for temporaries and vertex outputs.
            ID address = 0;               ///< Signed offset for relative reads of transform constants.
        };

        /// Generates the uniform-driven counterpart of FragmentTranslator for one set of sampler dimensions.
        class GeneralFragmentWriter : GeneralWriter
        {
        public:
            /// Opens a fragment module and copies its fixed interface requirements.
            ///
            /// @param shaderVariant Sampler dimensions and color interpolation for the module.
            explicit GeneralFragmentWriter(const GeneralFragmentVariant& shaderVariant) :
                GeneralWriter(spv::ExecutionModel::Fragment),
                variant(shaderVariant)
            {
            }

            /// Emits texture evaluation, the bounded combiner loop and the final alpha test.
            ///
            /// @return Completed SPIR-V fragment module in word order.
            std::vector<std::uint32_t> Write()
            {
                constexpr std::array<std::uint32_t, 13> Lengths = { CombinerStages, CombinerStages, 2, 1, 1, TextureStages, TextureStages, TextureStages, TextureStages, TextureStages, CombinerStages, 1, 1 };
                constexpr std::array<ScalarKind, 13> Kinds = { Float, Float, Float, Float, Float, Float, Float, Float, Float, Float, UInt, UInt, UInt };
                block = writer.UniformBlock(UniformSet, FragmentConstantsBinding, Lengths, Kinds, "GeneralFragmentConstants");
                const ShaderValue control = writer.Member(block, 11, 0u);
                combinerControl = writer.Component(control, 0);
                finalInputs0 = writer.Component(control, 1);
                finalInputs1 = writer.Component(control, 2);
                stageProgram = writer.Component(control, 3);
                const ShaderValue stages = writer.Member(block, 12, 0u);
                otherStageInput = writer.Component(stages, 0);
                dotMapping = writer.Component(stages, 1);
                clipPlaneMode = writer.Component(stages, 2);
                flags = writer.Component(stages, 3);
                for (std::uint32_t stage = 0; stage < TextureStages; stage++)
                {
                    samplers[stage] = writer.Sampler(TextureSet, FirstTextureBinding + stage, Dimension(stage));
                    dot[stage] = writer.Variable(Float, 1, writer.Constant(0.0f));
                }
                registers = writer.ArrayVariable(Registers, Zero4());
                DeclareInputs();
                for (std::uint32_t stage = 0; stage < TextureStages; stage++)
                {
                    Fetch(stage);
                }
                for (std::uint32_t stage = 0; stage < TextureStages; stage++)
                {
                    const ShaderValue kill = All({ writer.BitSet(flags, stage), Samples(Mode(stage)), writer.Compare(spv::Op::OpFOrdEqual, writer.Component(Texture(stage), 3), writer.Constant(0.0f)) });
                    writer.DiscardIf(kill);
                }
                const ShaderValue spareAlpha = writer.Select(NotEquals(Mode(0), 0), writer.Component(Texture(0), 3), writer.Constant(1.0f));
                Set(Spare0, writer.Compose({ writer.Constant({ 0.0f, 0.0f, 0.0f }), spareAlpha }));
                const ShaderValue stageCount = writer.Bitcast(ShaderValue{ writer.GetBuilder().GLSL(writer.Type(UInt), GLSLstd450UMin, { writer.Bits(combinerControl, 0, 8).ID, U(CombinerStages).ID }), UInt, 1 }, ScalarKind::Int);
                writer.Loop(stageCount, [&](ShaderValue stage)
                {
                    CombinerStage(writer.Bitcast(stage, UInt));
                });
                const ShaderValue color = FinalCombiner();
                writer.IfThen(writer.BitSet(flags, 8), [&]
                {
                    AlphaTest(writer.Component(color, 3));
                });
                writer.Store(writer.Output(Float, 4, 0), color);
                return writer.Finish();
            }

        private:
            /// Size of the register bank addressed by four-bit combiner selectors.
            static constexpr std::uint32_t Registers = 16;
            static constexpr std::uint32_t Factor0 = 0x1;  ///< First constant color slot, updated for each combiner.
            static constexpr std::uint32_t Factor1 = 0x2;  ///< Second constant color slot, updated for each combiner.
            static constexpr std::uint32_t Fog = 0x3;      ///< Fog RGB and the interpolated factor in alpha.
            static constexpr std::uint32_t Diffuse = 0x4;  ///< Writable primary color slot.
            static constexpr std::uint32_t Specular = 0x5; ///< Writable secondary color slot.
            /// First of four consecutive slots holding texture stage results.
            static constexpr std::uint32_t Texture0 = 0x8;
            /// Scratch register supplying the mux predicate and default final color.
            static constexpr std::uint32_t Spare0 = 0xC;
            /// Final combiner slot holding the adjusted sum of specular and spare zero.
            static constexpr std::uint32_t Sum = 0xE;
            static constexpr std::uint32_t Product = 0xF; ///< Final combiner slot holding the RGB product of E and F.

            /// Chooses the sampler type at module generation time.
            ///
            /// @param stage Texture stage selected at module generation time.
            /// @return Cube, 3D or default 2D dimension for this variant.
            spv::Dim Dimension(std::uint32_t stage) const
            {
                switch (variant.Dimensions[stage])
                {
                case TextureKind::Cube:
                    return spv::Dim::Cube;
                case TextureKind::Volume:
                    return spv::Dim::Dim3D;
                default:
                    return spv::Dim::Dim2D;
                }
            }

            /// Reads the operation assigned to one texture stage.
            ///
            /// @param stage Texture stage selected at module generation time.
            /// @return Five-bit mode from the packed texture program.
            ShaderValue Mode(std::uint32_t stage)
            {
                return writer.Bits(stageProgram, stage * 5, 5);
            }

            /// Reads the per-draw texture addressing mode.
            ///
            /// @param stage Texture stage selected at module generation time.
            /// @return Two-bit code for absent, normalized, texel-addressed or other textures.
            ShaderValue Kind(std::uint32_t stage)
            {
                return writer.Bits(flags, 16 + stage * 2, 2);
            }

            /// Emits the runtime equivalent of StageSamples.
            ///
            /// @param stageMode Five-bit texture operation.
            /// @return Predicate true for modes that read a texture and can trigger alpha kill.
            ShaderValue Samples(ShaderValue stageMode)
            {
                return writer.LogicalNot(Any({ writer.Equals(stageMode, 0x00), writer.Equals(stageMode, 0x04), writer.Equals(stageMode, 0x05), writer.Equals(stageMode, 0x0A), writer.Equals(stageMode, 0x11) }));
            }

            /// Reads a fixed slot of the combiner register bank.
            ///
            /// @param number Combiner register number.
            /// @return Current four-component register contents.
            ShaderValue Reg(std::uint32_t number)
            {
                return At(registers, number);
            }

            /// Replaces all four components of a combiner register.
            ///
            /// @param number Combiner register number.
            /// @param value New RGBA contents.
            void Set(std::uint32_t number, ShaderValue value)
            {
                writer.Store(writer.Element(registers, U(number)), value);
            }

            /// Reads a texture register selected when generating the module.
            ///
            /// @param stage Texture stage selected at module generation time.
            /// @return Current contents of the stage register.
            ShaderValue Texture(std::uint32_t stage)
            {
                return Reg(Texture0 + stage);
            }

            /// Reads a texture register selected at shader runtime.
            ///
            /// @param stage Computed texture stage index.
            /// @return Current contents of the stage register.
            ShaderValue Texture(ShaderValue stage)
            {
                return At(registers, writer.Add(stage, U(Texture0)));
            }

            /// Loads the varyings and selects face colors and fog as in FragmentTranslator::DeclareInputs.
            void DeclareInputs()
            {
                const bool flat = variant.FlatShading;
                const auto load = [&](std::uint32_t location, bool flatColor)
                {
                    return writer.Load(writer.Input(Float, 4, location, flatColor), Float, 4);
                };
                const ShaderValue diffuse = load(DiffuseVarying, flat);
                const ShaderValue specular = load(SpecularVarying, flat);
                const ShaderValue backDiffuse = load(BackDiffuseVarying, flat);
                const ShaderValue backSpecular = load(BackSpecularVarying, flat);
                for (std::uint32_t stage = 0; stage < TextureStages; stage++)
                {
                    coordinates[stage] = load(FirstTextureVarying + stage, false);
                }
                const ShaderValue fog = writer.Component(load(FogVarying, false), 0);
                const ShaderValue front = writer.Load(writer.BuiltInInput(spv::BuiltIn::FrontFacing, ScalarKind::Bool, 1), ScalarKind::Bool, 1);
                const ShaderValue back = writer.LogicalAnd(writer.BitSet(flags, 12), writer.LogicalNot(front));
                Set(Diffuse, writer.Select(back, backDiffuse, diffuse));
                Set(Specular, writer.Select(back, backSpecular, specular));
                const ShaderValue fogColor = writer.Member(block, 3, 0u);
                Set(Fog, writer.Compose({ writer.Swizzle(fogColor, { 0, 1, 2 }), writer.Clamp(fog, 0.0f, 1.0f) }));
            }

            /// Adapts 2D coordinates to the sampler dimension as in FragmentTranslator::Sample2D.
            ///
            /// @param stage Stage owning the sampler.
            /// @param location Coordinate pair in the units selected by the stage.
            /// @return Filtered sample or opaque black for an absent image.
            ShaderValue Sample2D(std::uint32_t stage, ShaderValue location)
            {
                switch (variant.Dimensions[stage])
                {
                case TextureKind::Cube:
                    return writer.Sample(samplers[stage], spv::Dim::Cube, writer.Compose({ location, writer.Constant(1.0f) }));
                case TextureKind::Volume:
                    return writer.Sample(samplers[stage], spv::Dim::Dim3D, writer.Compose({ location, writer.Constant(0.0f) }));
                default:
                    break;
                }
                const ShaderValue scale = writer.Swizzle(writer.Member(block, 5, stage), { 0, 1 });
                const ShaderValue scaled = writer.Select(writer.Equals(Kind(stage), 2), writer.Multiply(location, scale), location);
                // TextureSpread asks for one tap where the stage takes no box of them.
                const ShaderValue texel = SampleBox(writer, samplers[stage], scaled, writer.Member(block, 8, stage));
                return writer.Select(writer.Equals(Kind(stage), 0), writer.Constant({ 0.0f, 0.0f, 0.0f, 1.0f }), texel);
            }

            /// Samples a cube or volume using all three supplied components.
            ///
            /// @param stage Stage owning the sampler.
            /// @param location Direction or three-dimensional texture coordinate.
            /// @return Sample color, using xy only for a 2D stage.
            ShaderValue Sample3D(std::uint32_t stage, ShaderValue location)
            {
                switch (variant.Dimensions[stage])
                {
                case TextureKind::Cube:
                    return writer.Sample(samplers[stage], spv::Dim::Cube, location);
                case TextureKind::Volume:
                    return writer.Sample(samplers[stage], spv::Dim::Dim3D, location);
                default:
                    return Sample2D(stage, writer.Swizzle(location, { 0, 1 }));
                }
            }

            /// Decodes normalized byte channels using offsets on either side of 128.
            ///
            /// @param unsignedValue Normalized unsigned components.
            /// @param low Offset for bytes below 128.
            /// @param high Offset for bytes from 128 upward.
            /// @param divisor Nonzero normalization scale.
            /// @return Adjusted channel values divided by the normalization scale.
            ShaderValue SignedBytes(ShaderValue unsignedValue, float low, float high, float divisor)
            {
                const ShaderValue bytes = writer.Multiply(unsignedValue, writer.Constant(255.0f));
                const ShaderValue upper = writer.Compare(spv::Op::OpFOrdGreaterThanEqual, bytes, writer.Constant(128.0f));
                const std::uint32_t n = bytes.Components;
                std::vector<ShaderValue> lanes;
                for (std::uint32_t lane = 0; lane < n; lane++)
                {
                    lanes.push_back(writer.Select(writer.Component(upper, lane), writer.Constant(high), writer.Constant(low)));
                }
                const ShaderValue offset = n == 1 ? lanes[0] : writer.Compose(lanes);
                return writer.Divide(writer.Subtract(bytes, offset), writer.Constant(divisor));
            }

            /// Interprets a previous stage's RGB using the mappings of FragmentTranslator::DotInput.
            ///
            /// @param mapping Three-bit conversion selector.
            /// @param source Texture register index.
            /// @return Mapped three-component operand or raw RGB for the default mapping.
            ShaderValue DotInput(ShaderValue mapping, ShaderValue source)
            {
                const ShaderValue color = writer.Swizzle(Texture(source), { 0, 1, 2 });
                ShaderValue result = color;
                result = writer.Select(writer.Equals(mapping, 1), SignedBytes(color, 128.0f, 128.0f, 127.0f), result);
                result = writer.Select(writer.Equals(mapping, 2), SignedBytes(color, -0.5f, 255.5f, 127.5f), result);
                result = writer.Select(writer.Equals(mapping, 3), SignedBytes(color, 0.0f, 256.0f, 127.0f), result);
                return result;
            }

            /// Extracts the dependency of a texture stage.
            ///
            /// @param stage Texture stage selected at module generation time.
            /// @return Source stage encoded for stages two and three, otherwise zero.
            ShaderValue InputStage(std::uint32_t stage)
            {
                switch (stage)
                {
                case 2:
                    return writer.Bits(otherStageInput, 16, 2);
                case 3:
                    return writer.Bits(otherStageInput, 20, 2);
                default:
                    return U(0);
                }
            }

            /// Decodes the signed conversion applied to the dot operand.
            ///
            /// @param stage Texture stage selected at module generation time.
            /// @return Three-bit mapping or zero for the first stage.
            ShaderValue DotMapping(std::uint32_t stage)
            {
                return stage == 0 ? U(0) : writer.Bits(dotMapping, (stage - 1) * 4, 3);
            }

            /// Combines interpolated coordinates with a mapped texture register.
            ///
            /// @param coordinateStage Stage supplying the coordinates.
            /// @param mappingStage Stage choosing the source register and mapping.
            /// @return Scalar product of xyz and the selected RGB components.
            ShaderValue DotProduct(std::uint32_t coordinateStage, std::uint32_t mappingStage)
            {
                return writer.Dot(writer.Swizzle(coordinates[coordinateStage], { 0, 1, 2 }), DotInput(DotMapping(mappingStage), InputStage(mappingStage)));
            }

            /// Recovers a previous dot result for a dependent lookup.
            ///
            /// @param stage Current texture stage.
            /// @param back Number of stages to look back.
            /// @return Saved scalar, zero before the first stage or if no product was written.
            ShaderValue EarlierDot(std::uint32_t stage, std::uint32_t back)
            {
                return stage < back ? writer.Constant(0.0f) : writer.Load(dot[stage - back], Float, 1);
            }

            /// Emits a runtime branch for each operation handled by FragmentTranslator::Fetch and saves the
            /// resulting texture register.
            ///
            /// @param stage Texture stage selected at module generation time.
            void Fetch(std::uint32_t stage)
            {
                const ShaderValue stageCoordinates = coordinates[stage];
                const ShaderValue q = writer.Component(stageCoordinates, 3);
                const ShaderValue stageMode = Mode(stage);
                const ID result = writer.Variable(Float, 4, Zero4());
                const auto when = [&](std::initializer_list<std::uint32_t> modes, auto&& body)
                {
                    ShaderValue condition = writer.ConstantBool(false);
                    for (const std::uint32_t number : modes)
                    {
                        condition = writer.LogicalOr(condition, writer.Equals(stageMode, number));
                    }
                    writer.IfThen(condition, body);
                };
                when({ 0x00 }, [&]
                {
                    writer.Store(result, writer.Constant({ 0.0f, 0.0f, 0.0f, 1.0f }));
                });
                when({ 0x01 }, [&]
                {
                    writer.Store(result, Sample2D(stage, writer.Divide(writer.Swizzle(stageCoordinates, { 0, 1 }), q)));
                });
                when({ 0x02 }, [&]
                {
                    writer.Store(result, Sample3D(stage, writer.Divide(writer.Swizzle(stageCoordinates, { 0, 1, 2 }), q)));
                });
                when({ 0x03 }, [&]
                {
                    writer.Store(result, Sample3D(stage, writer.Swizzle(stageCoordinates, { 0, 1, 2 })));
                });
                when({ 0x04 }, [&]
                {
                    writer.Store(result, writer.Clamp(stageCoordinates, 0.0f, 1.0f));
                });
                when({ 0x05 }, [&]
                {
                    for (std::uint32_t lane = 0; lane < 4; lane++)
                    {
                        const ShaderValue value = writer.Component(stageCoordinates, lane);
                        const ShaderValue atOrAbove = writer.Compare(spv::Op::OpFOrdGreaterThanEqual, value, writer.Constant(0.0f));
                        const ShaderValue below = writer.Compare(spv::Op::OpFOrdLessThan, value, writer.Constant(0.0f));
                        writer.DiscardIf(writer.Select(writer.BitSet(clipPlaneMode, stage * 4 + lane), atOrAbove, below));
                    }
                });
                when({ 0x06, 0x07 }, [&]
                {
                    const ShaderValue source = Texture(InputStage(stage));
                    const ShaderValue delta = writer.Swizzle(SignedBytes(writer.Swizzle(source, { 2, 1, 0 }), 0.0f, 256.0f, 127.0f), { 0, 1 });
                    const ShaderValue matrix = writer.Member(block, 6, stage);
                    const ShaderValue offset = writer.Compose({ writer.Dot(writer.Swizzle(matrix, { 0, 2 }), delta), writer.Dot(writer.Swizzle(matrix, { 1, 3 }), delta) });
                    const ShaderValue texel = Sample2D(stage, writer.Add(writer.Swizzle(stageCoordinates, { 0, 1 }), offset));
                    const ShaderValue luminance = writer.Member(block, 7, stage);
                    const ShaderValue factor = writer.Add(writer.Multiply(writer.Component(luminance, 0), writer.Component(source, 0)), writer.Component(luminance, 1));
                    writer.Store(result, writer.Select(writer.Equals(stageMode, 0x07), writer.Multiply(texel, factor), texel));
                });
                when({ 0x09 }, [&]
                {
                    const ShaderValue product = DotProduct(stage, stage);
                    writer.Store(dot[stage], product);
                    writer.Store(result, Sample2D(stage, writer.Compose({ EarlierDot(stage, 1), product })));
                });
                when({ 0x0A, 0x11 }, [&]
                {
                    writer.Store(dot[stage], DotProduct(stage, stage));
                });
                when({ 0x0B }, [&]
                {
                    // At stage 2: stage 3's product early, for the normal.
                    const ShaderValue product = DotProduct(stage, stage);
                    writer.Store(dot[stage], product);
                    if (stage + 1 < TextureStages)
                    {
                        const ShaderValue next = DotProduct(stage + 1, stage + 1);
                        writer.Store(result, Sample3D(stage, writer.Compose({ EarlierDot(stage, 1), product, next })));
                    }
                });
                when({ 0x0C }, [&]
                {
                    if (stage < 2)
                    {
                        return;
                    }
                    // At stage 3: the eye vector from the three stages' w.
                    const ShaderValue product = DotProduct(stage, stage);
                    writer.Store(dot[stage], product);
                    const ShaderValue normal = writer.Compose({ EarlierDot(stage, 2), EarlierDot(stage, 1), product });
                    const ShaderValue eye = writer.Compose({ writer.Component(coordinates[stage - 2], 3), writer.Component(coordinates[stage - 1], 3), writer.Component(coordinates[stage], 3) });
                    const ShaderValue scaled = writer.Divide(writer.Multiply(writer.Multiply(normal, writer.Constant(2.0f)), writer.Dot(normal, eye)), writer.Dot(normal, normal));
                    writer.Store(result, Sample3D(stage, writer.Subtract(scaled, eye)));
                });
                when({ 0x0D, 0x0E }, [&]
                {
                    const ShaderValue product = DotProduct(stage, stage);
                    writer.Store(dot[stage], product);
                    writer.Store(result, Sample3D(stage, writer.Compose({ EarlierDot(stage, 2), EarlierDot(stage, 1), product })));
                });
                when({ 0x0F }, [&]
                {
                    writer.Store(result, Sample2D(stage, writer.Swizzle(Texture(InputStage(stage)), { 3, 0 })));
                });
                when({ 0x10 }, [&]
                {
                    writer.Store(result, Sample2D(stage, writer.Swizzle(Texture(InputStage(stage)), { 1, 2 })));
                });
                Set(Texture0 + stage, Load4(result));
            }

            /// Applies the register selection and conversion rules of FragmentTranslator::Input.
            ///
            /// @param byte Combiner input byte containing register and mapping bits.
            /// @param alphaPortion True for alpha or blue, false for RGB or replicated alpha.
            /// @return Mapped RGB triplet or scalar for the alpha portion.
            ShaderValue Input(ShaderValue byte, bool alphaPortion)
            {
                const ShaderValue whole = At(registers, writer.Bits(byte, 0, 4));
                const ShaderValue alpha = writer.BitSet(byte, 4);
                ShaderValue v;
                if (alphaPortion)
                {
                    v = writer.Select(alpha, writer.Component(whole, 3), writer.Component(whole, 2));
                }
                else
                {
                    v = writer.Select(alpha, writer.Splat(writer.Component(whole, 3), 3), writer.Swizzle(whole, { 0, 1, 2 }));
                }
                const ShaderValue mapping = writer.Integer(spv::Op::OpBitwiseAnd, byte, U(0xE0));
                const ShaderValue positive = writer.Maximum(v, writer.Constant(0.0f));
                ShaderValue result = writer.Negate(v);
                result = writer.Select(writer.Equals(mapping, 0xC0), v, result);
                result = writer.Select(writer.Equals(mapping, 0xA0), writer.Add(writer.Negate(positive), writer.Constant(0.5f)), result);
                result = writer.Select(writer.Equals(mapping, 0x80), writer.Subtract(positive, writer.Constant(0.5f)), result);
                result = writer.Select(writer.Equals(mapping, 0x60), writer.Add(writer.Multiply(positive, writer.Constant(-2.0f)), writer.Constant(1.0f)), result);
                result = writer.Select(writer.Equals(mapping, 0x40), writer.Subtract(writer.Multiply(positive, writer.Constant(2.0f)), writer.Constant(1.0f)), result);
                result = writer.Select(writer.Equals(mapping, 0x20), writer.Subtract(writer.Constant(1.0f), writer.Clamp(v, 0.0f, 1.0f)), result);
                result = writer.Select(writer.Equals(mapping, 0x00), positive, result);
                return result;
            }

            /// Selects one packed combiner operand.
            ///
            /// @param inputs Word of input selectors.
            /// @param shift Bit offset of the byte within the word.
            /// @return Eight bits containing the register, channel and mapping.
            ShaderValue InputByte(ShaderValue inputs, std::uint32_t shift)
            {
                return writer.Bits(inputs, shift, 8);
            }

            /// Selects the bias and shift of FragmentTranslator::MapOutput at runtime.
            ///
            /// @param v Raw color or alpha result.
            /// @param mapping Scale and bias flags.
            /// @return Adjusted value before clamping, unchanged for unrecognized mappings.
            ShaderValue MapOutput(ShaderValue v, ShaderValue mapping)
            {
                ShaderValue result = v;
                result = writer.Select(writer.Equals(mapping, 0x08), writer.Subtract(v, writer.Constant(0.5f)), result);
                result = writer.Select(writer.Equals(mapping, 0x10), writer.Multiply(v, writer.Constant(2.0f)), result);
                result = writer.Select(writer.Equals(mapping, 0x18), writer.Multiply(writer.Subtract(v, writer.Constant(0.5f)), writer.Constant(2.0f)), result);
                result = writer.Select(writer.Equals(mapping, 0x20), writer.Multiply(v, writer.Constant(4.0f)), result);
                result = writer.Select(writer.Equals(mapping, 0x30), writer.Divide(v, writer.Constant(2.0f)), result);
                return result;
            }

            /// Conditional register update held until both portions have read the previous stage.
            struct PortionWrite
            {
                ShaderValue Register; ///< Computed destination in the combiner register bank.
                ShaderValue Value;    ///< Four-lane result prepared for a masked store.
                std::uint32_t Mask;   ///< Component bits to update, with alpha in bit zero.
                /// Whether the write happens, beyond its register being writable.
                ShaderValue Condition;
            };

            /// Tests whether a combiner can modify a register.
            ///
            /// @param number Destination number decoded from the output word.
            /// @return True for primary or secondary color, texture and spare registers.
            ShaderValue Writable(ShaderValue number)
            {
                return Any({ writer.Equals(number, Diffuse), writer.Equals(number, Specular), writer.LogicalAnd(writer.Compare(spv::Op::OpUGreaterThanEqual, number, U(Texture0)), LessEqual(number, 0xD)) });
            }

            /// Computes the RGB or alpha results of FragmentTranslator::Portion without updating the register
            /// bank.
            ///
            /// @param inputs Packed A through D operands.
            /// @param outputs Encoded destinations and operation flags.
            /// @param alpha True for the scalar alpha portion.
            /// @param writes Receives updates for later conditional stores.
            void Portion(ShaderValue inputs, ShaderValue outputs, bool alpha, std::vector<PortionWrite>& writes)
            {
                const ShaderValue a = Input(InputByte(inputs, 24), alpha);
                const ShaderValue b = Input(InputByte(inputs, 16), alpha);
                const ShaderValue c = Input(InputByte(inputs, 8), alpha);
                const ShaderValue d = Input(InputByte(inputs, 0), alpha);
                const ShaderValue outputFlags = writer.Integer(spv::Op::OpShiftRightLogical, outputs, U(12));
                const ShaderValue mapping = writer.Integer(spv::Op::OpBitwiseAnd, outputFlags, U(0x38));
                const std::uint32_t components = alpha ? 1 : 3;
                const ShaderValue abRaw = writer.Select(writer.BitSet(outputFlags, 1), writer.Resize(writer.Dot(a, b), components), writer.Resize(writer.Multiply(a, b), components));
                const ShaderValue cdRaw = writer.Select(writer.BitSet(outputFlags, 0), writer.Resize(writer.Dot(c, d), components), writer.Resize(writer.Multiply(c, d), components));
                const ShaderValue ab = writer.Clamp(MapOutput(abRaw, mapping), -1.0f, 1.0f);
                const ShaderValue cd = writer.Clamp(MapOutput(cdRaw, mapping), -1.0f, 1.0f);
                const ShaderValue spareAlpha = writer.Component(Reg(Spare0), 3);
                const ShaderValue halfway = writer.Compare(spv::Op::OpFOrdGreaterThanEqual, spareAlpha, writer.Constant(0.5f));
                const ShaderValue lowBit = writer.Equals(writer.Integer(spv::Op::OpBitwiseAnd, writer.ConvertToInt(writer.Multiply(spareAlpha, writer.Constant(255.0f))), I(1)), 1);
                const ShaderValue condition = writer.Select(writer.BitSet(combinerControl, 8), halfway, lowBit);
                const ShaderValue sumRaw = writer.Select(writer.BitSet(outputFlags, 2), writer.Select(condition, cdRaw, abRaw), writer.Add(abRaw, cdRaw));
                const ShaderValue sum = writer.Clamp(MapOutput(sumRaw, mapping), -1.0f, 1.0f);
                const ShaderValue always = writer.ConstantBool(true);
                const auto record = [&](ShaderValue number, ShaderValue value)
                {
                    if (alpha)
                    {
                        writes.push_back({ number, writer.Splat(value, 4), 0x1, always });
                    }
                    else
                    {
                        writes.push_back({ number, writer.Compose({ value, writer.Constant(0.0f) }), 0xE, always });
                    }
                };
                const ShaderValue abTarget = writer.Bits(outputs, 4, 4);
                const ShaderValue cdTarget = writer.Bits(outputs, 0, 4);
                record(abTarget, ab);
                if (!alpha)
                {
                    writes.push_back({ abTarget, writer.Splat(writer.Component(ab, 2), 4), 0x1, writer.BitSet(outputFlags, 7) });
                }
                record(cdTarget, cd);
                if (!alpha)
                {
                    writes.push_back({ cdTarget, writer.Splat(writer.Component(cd, 2), 4), 0x1, writer.BitSet(outputFlags, 6) });
                }
                record(writer.Bits(outputs, 8, 4), sum);
            }

            /// Loads per-stage factors and commits both portions together as in
            /// FragmentTranslator::CombinerStage.
            ///
            /// @param stage Unsigned index supplied by the combiner loop.
            void CombinerStage(ShaderValue stage)
            {
                const ShaderValue factor0 = writer.Select(writer.BitSet(combinerControl, 12), stage, U(0));
                const ShaderValue factor1 = writer.Select(writer.BitSet(combinerControl, 16), stage, U(0));
                Set(Factor0, writer.Member(block, 0, factor0));
                Set(Factor1, writer.Member(block, 1, factor1));
                const ShaderValue words = writer.Member(block, 10, stage);
                std::vector<PortionWrite> writes;
                Portion(writer.Component(words, 0), writer.Component(words, 1), false, writes);
                Portion(writer.Component(words, 2), writer.Component(words, 3), true, writes);
                for (const PortionWrite& write : writes)
                {
                    writer.IfThen(writer.LogicalAnd(write.Condition, Writable(write.Register)), [&]
                    {
                        writer.StoreMasked(writer.Element(registers, write.Register), write.Value, write.Mask);
                    });
                }
            }

            /// Evaluates the final expression and fallback of FragmentTranslator::FinalCombiner.
            ///
            /// @return Clamped RGBA color or fogged spare zero when both final input words are zero.
            ShaderValue FinalCombiner()
            {
                Set(Factor0, writer.Member(block, 2, 0u));
                Set(Factor1, writer.Member(block, 2, 1u));
                const ShaderValue finalFlags = writer.Bits(finalInputs1, 0, 8);
                const ShaderValue specularRGB = writer.Swizzle(Reg(Specular), { 0, 1, 2 });
                const ShaderValue spareRGB = writer.Swizzle(Reg(Spare0), { 0, 1, 2 });
                const ShaderValue specular = writer.Select(writer.BitSet(finalFlags, 6), writer.Subtract(writer.Constant(1.0f), specularRGB), specularRGB);
                const ShaderValue spare = writer.Select(writer.BitSet(finalFlags, 5), writer.Subtract(writer.Constant(1.0f), spareRGB), spareRGB);
                const ShaderValue sumRaw = writer.Add(specular, spare);
                const ShaderValue sum = writer.Select(writer.BitSet(finalFlags, 7), writer.Clamp(sumRaw, 0.0f, 1.0f), sumRaw);
                Set(Sum, writer.Compose({ sum, writer.Constant(0.0f) }));
                const ShaderValue e = Input(InputByte(finalInputs1, 24), false);
                const ShaderValue f = Input(InputByte(finalInputs1, 16), false);
                Set(Product, writer.Compose({ writer.Multiply(e, f), writer.Constant(0.0f) }));
                const ShaderValue a = Input(InputByte(finalInputs0, 24), false);
                const ShaderValue b = Input(InputByte(finalInputs0, 16), false);
                const ShaderValue c = Input(InputByte(finalInputs0, 8), false);
                const ShaderValue d = Input(InputByte(finalInputs0, 0), false);
                const ShaderValue g = Input(InputByte(finalInputs1, 8), true);
                const ShaderValue rgb = writer.Add(d, writer.Mix(c, b, a));
                const ShaderValue combined = writer.Compose({ writer.Clamp(rgb, 0.0f, 1.0f), writer.Clamp(g, 0.0f, 1.0f) });
                // Without a final combiner, the result is r0, fogged.
                const ShaderValue fog = Reg(Fog);
                const ShaderValue spare0 = Reg(Spare0);
                const ShaderValue fogged = writer.Mix(writer.Swizzle(fog, { 0, 1, 2 }), writer.Clamp(writer.Swizzle(spare0, { 0, 1, 2 }), 0.0f, 1.0f), writer.Component(fog, 3));
                const ShaderValue plain = writer.Compose({ fogged, writer.Clamp(writer.Component(spare0, 3), 0.0f, 1.0f) });
                return writer.Select(writer.LogicalAnd(writer.Equals(finalInputs0, 0), writer.Equals(finalInputs1, 0)), plain, combined);
            }

            /// Emits the byte-range comparison of FragmentTranslator::AlphaTest and discards failing fragments.
            ///
            /// @param alpha Normalized final alpha.
            void AlphaTest(ShaderValue alpha)
            {
                const ShaderValue value = writer.Extended(GLSLstd450Round, writer.Multiply(alpha, writer.Constant(255.0f)));
                const ShaderValue reference = writer.Component(writer.Member(block, 4, 0u), 0);
                const ShaderValue function = writer.Bits(flags, 9, 3);
                ShaderValue passes = writer.ConstantBool(true);
                const auto test = [&](std::uint32_t number, spv::Op opcode)
                {
                    passes = writer.Select(writer.Equals(function, number), writer.Compare(opcode, value, reference), passes);
                };
                test(1, spv::Op::OpFOrdLessThan);
                test(2, spv::Op::OpFOrdEqual);
                test(3, spv::Op::OpFOrdLessThanEqual);
                test(4, spv::Op::OpFOrdGreaterThan);
                test(5, spv::Op::OpFOrdNotEqual);
                test(6, spv::Op::OpFOrdGreaterThanEqual);
                passes = writer.Select(writer.Equals(function, 0), writer.ConstantBool(false), passes);
                writer.DiscardIf(writer.LogicalNot(passes));
            }

            GeneralFragmentVariant variant;           ///< Color interpolation and sampler dimensions fixed for this module.
            ID block = 0;                             ///< Uniform block containing FragmentConstants followed by GeneralFragmentData.
            ShaderValue combinerControl;              ///< Stage count, mux selector and per-stage factor controls.
            ShaderValue finalInputs0;                 ///< Packed final operands A through D.
            ShaderValue finalInputs1;                 ///< Packed final operands E through G and sum flags.
            ShaderValue stageProgram;                 ///< Five-bit texture operation for each stage.
            ShaderValue otherStageInput;              ///< Source texture selectors for dependent reads.
            ShaderValue dotMapping;                   ///< Signed RGB conversions for texture dot products.
            ShaderValue clipPlaneMode;                ///< Discard sign selected for each coordinate by the clip plane mode.
            ShaderValue flags;                        ///< Alpha kill and comparison modes, two-sided lighting and texture kinds.
            std::array<ID, TextureStages> samplers{}; ///< Combined image and sampler variables per texture stage.
            /// Interpolated texture vectors including the projection divisor.
            std::array<ShaderValue, TextureStages> coordinates{};
            std::array<ID, TextureStages> dot{}; ///< Pointers to scalar dot results initially set to zero.
            ID registers = 0;                    ///< Local array of four-component combiner registers.
        };
    }

    GeneralVertexVariant GeneralVariant(const VertexShaderKey& key) noexcept
    {
        return { .FlatShading = key.FlatShading };
    }

    GeneralFragmentVariant GeneralVariant(const FragmentShaderKey& key) noexcept
    {
        GeneralFragmentVariant variant{ .FlatShading = key.FlatShading };
        for (std::uint32_t stage = 0; stage < TextureStages; stage++)
        {
            const TextureKind kind = key.Textures[stage];
            variant.Dimensions[stage] = kind == TextureKind::Cube || kind == TextureKind::Volume ? kind : TextureKind::Normalized2D;
        }
        return variant;
    }

    std::uint32_t VariantIndex(const GeneralFragmentVariant& variant) noexcept
    {
        std::uint32_t index = variant.FlatShading ? 1 : 0;
        for (std::uint32_t stage = 0; stage < TextureStages; stage++)
        {
            const TextureKind kind = variant.Dimensions[stage];
            std::uint32_t code = 0;
            if (kind == TextureKind::Cube)
            {
                code = 1;
            }
            else if (kind == TextureKind::Volume)
            {
                code = 2;
            }
            index |= code << (1 + stage * 2);
        }
        return index;
    }

    void FillGeneralData(const VertexShaderKey& key, GeneralVertexData& data) noexcept
    {
        const auto count = static_cast<std::uint32_t>(std::min<std::size_t>(key.Instructions.size(), VertexProgramSlots));
        std::uint32_t decode = 0;
        for (std::uint32_t attribute = 0; attribute < AttributeCount; attribute++)
        {
            decode |= static_cast<std::uint32_t>(key.Decode[attribute]) << (attribute * 2);
        }
        data.Flags = {
            static_cast<std::uint32_t>(key.Program) | static_cast<std::uint32_t>(key.Fog) << 4 | static_cast<std::uint32_t>(key.FogFrom) << 8 | static_cast<std::uint32_t>(key.TextureMatrices) << 12,
            key.ArrayInputs,
            key.Program ? count : 0,
            decode,
        };
        if (key.Program)
        {
            std::copy_n(key.Instructions.begin(), count, data.Instructions.begin());
        }
    }

    void FillGeneralData(const FragmentShaderKey& key, GeneralFragmentData& data) noexcept
    {
        for (std::uint32_t stage = 0; stage < CombinerStages; stage++)
        {
            data.Combiners[stage] = { key.ColorInputs[stage], key.ColorOutputs[stage], key.AlphaInputs[stage], key.AlphaOutputs[stage] };
        }
        data.Control = { key.CombinerControl, key.FinalInputs0, key.FinalInputs1, key.StageProgram };
        std::uint32_t flags = key.AlphaKill | static_cast<std::uint32_t>(key.AlphaTest) << 8 | static_cast<std::uint32_t>(key.AlphaFunction & 7) << 9 | static_cast<std::uint32_t>(key.TwoSidedLighting) << 12;
        for (std::uint32_t stage = 0; stage < TextureStages; stage++)
        {
            std::uint32_t kind = 3;
            switch (key.Textures[stage])
            {
            case TextureKind::None:
                kind = 0;
                break;
            case TextureKind::Normalized2D:
                kind = 1;
                break;
            case TextureKind::Texel2D:
                kind = 2;
                break;
            default:
                break;
            }
            flags |= kind << (16 + stage * 2);
        }
        data.Stages = { key.OtherStageInput, key.DotMapping, key.ClipPlaneMode, flags };
    }

    std::vector<std::uint32_t> WriteGeneralVertexShader(const GeneralVertexVariant& variant)
    {
        return GeneralVertexWriter(variant).Write();
    }

    std::vector<std::uint32_t> WriteGeneralFragmentShader(const GeneralFragmentVariant& variant)
    {
        return GeneralFragmentWriter(variant).Write();
    }
}
