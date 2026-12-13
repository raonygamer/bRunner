// Translates NV2A vertex programs and the fixed-function vertex state to SPIR-V.
//
// The microcode's fields and the semantics of its operations follow xemu's GLSL
// generator, hw/xbox/nv2a/pgraph/glsl/vsh-prog.c, vsh-ff.c and vsh.c:
//   Copyright (c) 2014 Jannik Vogel
//   Copyright (c) 2012 espes
//   Copyright (c) 2025 Matt Borgerson
//   Based on Cxbx, VertexShader.cpp, Copyright (c) 2004 Aaron Robinson and Kingofc,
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

#include <runner/shader/nv2a/VertexShaderTranslator.hpp>

#include <runner/shader/nv2a/ShaderInterface.hpp>
#include <runner/shader/spirv/ShaderWriter.hpp>

#include <bit>
#include <limits>
#include <utility>

namespace runner::shader::nv2a
{
    /// Decodes NV2A vertex microcode and emits specialized SPIR-V operations.
    namespace
    {
        /// Module-local identifier of a register variable, uniform block or instruction result.
        using ID = ShaderWriter::ID;

        /// The fields of an instruction (xemu's field_mapping).
        struct Fields
        {
            const VertexInstruction& Words; ///< Raw four-word instruction, borrowed while decoding its fields.

            /// Extracts an unsigned field contained within one instruction word.
            ///
            /// @param word Word index from zero to three.
            /// @param bit Least significant bit of the field.
            /// @param length Field width below 32 bits.
            /// @return Selected bits shifted down to bit zero.
            std::uint32_t GetBits(std::uint32_t word, std::uint32_t bit, std::uint32_t length) const noexcept
            {
                return Words[word] >> bit & ((1u << length) - 1);
            }

            /// Selects the operation on operand C.
            ///
            /// @return Three-bit ILU opcode.
            std::uint32_t GetILU() const noexcept
            {
                return GetBits(1, 25, 3);
            }

            /// Selects the vector arithmetic operation.
            ///
            /// @return Four-bit MAC opcode.
            std::uint32_t GetMAC() const noexcept
            {
                return GetBits(1, 21, 4);
            }

            /// Decodes the constant index shared by all constant operands.
            ///
            /// @return Base index before any relative addressing.
            std::uint32_t GetConstant() const noexcept
            {
                return GetBits(1, 13, 8);
            }

            /// Selects the vertex input shared by input operands.
            ///
            /// @return Attribute number from zero to fifteen.
            std::uint32_t GetInput() const noexcept
            {
                return GetBits(1, 9, 4);
            }

            /// Selects temporary components written by the MAC.
            ///
            /// @return Four write bits, x in bit three.
            std::uint32_t GetOutputMACMask() const noexcept
            {
                return GetBits(3, 24, 4);
            }

            /// Decodes the shared temporary destination.
            ///
            /// @return Temporary number before the paired ILU override.
            std::uint32_t GetOutputRegister() const noexcept
            {
                return GetBits(3, 20, 4);
            }

            /// Selects temporary components written by the ILU.
            ///
            /// @return Four write bits, x in bit three.
            std::uint32_t GetOutputILUMask() const noexcept
            {
                return GetBits(3, 16, 4);
            }

            /// Selects lanes written separately to the output or constant destination.
            ///
            /// @return Four-bit mask, zero to suppress this write.
            std::uint32_t GetOutputMask() const noexcept
            {
                return GetBits(3, 12, 4);
            }

            /// Distinguishes the output and constant register banks.
            ///
            /// @return True for an output register, false for a constant.
            bool IsOutputToRegister() const noexcept
            {
                return GetBits(3, 11, 1) != 0;
            }

            /// Decodes the destination selected by the output mask.
            ///
            /// @return Eight-bit address whose low nibble selects an output register.
            std::uint32_t GetOutputAddress() const noexcept
            {
                return GetBits(3, 3, 8);
            }

            /// Chooses the arithmetic unit driving the output port.
            ///
            /// @return True for the ILU result, false for the MAC result.
            bool IsOutputFromILU() const noexcept
            {
                return GetBits(3, 2, 1) != 0;
            }

            /// Tests how constant operands are addressed.
            ///
            /// @return True to add the address register to the constant index.
            bool IsRelative() const noexcept
            {
                return GetBits(3, 1, 1) != 0;
            }

            /// Tests the program terminator.
            ///
            /// @return True if execution ends after this instruction.
            bool IsFinal() const noexcept
            {
                return GetBits(3, 0, 1) != 0;
            }
        };

        /// Selects the active instructions, including the one marked final.
        ///
        /// @param slots Uploaded instruction memory.
        /// @param start First slot of the program.
        /// @return Borrowed instructions up to the end of memory at most, empty for an invalid start.
        std::span<const VertexInstruction> ProgramWords(std::span<const VertexInstruction> slots, std::uint32_t start) noexcept
        {
            if (start >= slots.size())
            {
                return {};
            }
            const auto program = slots.subspan(start);
            for (std::size_t i = 0; i < program.size(); ++i)
            {
                if (Fields{ program[i] }.IsFinal())
                {
                    return program.first(i + 1);
                }
            }
            return program;
        }

        /// Decoded source selection and modifiers for operand A, B or C.
        struct Operand
        {
            bool Negate;                          ///< Whether to reverse the sign after swizzling.
            std::array<std::uint32_t, 4> Swizzle; ///< Source component for each result lane in xyzw order.
            std::uint32_t Register;               ///< Temporary register number when Mux selects a temporary.
            /// 1 a temporary, 2 an input, 3 a constant.
            std::uint32_t Mux;
        };

        /// Read the temporary named in the operand.
        constexpr std::uint32_t MuxTemporary = 1;
        /// Read the instruction's vertex attribute.
        constexpr std::uint32_t MuxInput = 2;
        /// Read the instruction's transform constant.
        constexpr std::uint32_t MuxConstant = 3;

        /// Vector arithmetic opcodes of the vertex program's multiply-add unit.
        enum MAC : std::uint32_t
        {
            MACNone,            ///< Leave the vector unit idle.
            MACMove,            ///< Copy A without arithmetic.
            MACMultiply,        ///< Multiply A and B with zero guarding.
            MACAdd,             ///< Add A and C.
            MACMultiplyAdd,     ///< Add C to the guarded product of A and B.
            MACDot3,            ///< Broadcast the dot product of the xyz components.
            MACDotHomogeneous,  ///< Dot A with B using one for A.w.
            MACDot4,            ///< Broadcast the four-component dot product.
            MACDistance,        ///< Form the distance vector (1, A.y times B.y, A.z, B.w).
            MACMinimum,         ///< Select the smaller lane of A and B.
            MACMaximum,         ///< Select the larger lane of A and B.
            MACSetLess,         ///< Write one where A is less than B and zero elsewhere.
            MACSetGreaterEqual, ///< Write one where A is at least B and zero elsewhere.
            MACAddressLoad      ///< Load the integer address register from A.x.
        };

        /// Operations issued in parallel with vector arithmetic, using operand C.
        enum ILU : std::uint32_t
        {
            ILUNone,                 ///< Leave the ILU idle.
            ILUMove,                 ///< Copy C without arithmetic.
            ILUReciprocal,           ///< Broadcast the reciprocal of C.x.
            ILUReciprocalClamped,    ///< Bound the reciprocal's magnitude before broadcasting.
            ILUReciprocalSquareRoot, ///< Broadcast the inverse square root of the magnitude of C.x.
            ILUExponent,             ///< Return two raised to the floor of C.x, its fractional part, two raised to C.x and one.
            ILULogarithm,            ///< Split the magnitude of C.x into exponent, mantissa, base-two logarithm and one.
            ILULight                 ///< Compute diffuse and specular lighting factors with a bounded exponent.
        };

        /// Decodes a source, replicating the first selected lane for scalar ILU operations.
        ///
        /// @param fields Current instruction.
        /// @param which Source selector, zero for A, one for B and two for C.
        /// @return Register selection, swizzle and sign applied to this source.
        Operand GetOperand(const Fields& fields, std::uint32_t which)
        {
            switch (which)
            {
            case 0:
                return { fields.GetBits(1, 8, 1) != 0, { fields.GetBits(1, 6, 2), fields.GetBits(1, 4, 2), fields.GetBits(1, 2, 2), fields.GetBits(1, 0, 2) }, fields.GetBits(2, 28, 4), fields.GetBits(2, 26, 2) };
            case 1:
                return { fields.GetBits(2, 25, 1) != 0, { fields.GetBits(2, 23, 2), fields.GetBits(2, 21, 2), fields.GetBits(2, 19, 2), fields.GetBits(2, 17, 2) }, fields.GetBits(2, 13, 4), fields.GetBits(2, 11, 2) };
            default: {
                Operand c{ fields.GetBits(2, 10, 1) != 0, { fields.GetBits(2, 8, 2), fields.GetBits(2, 6, 2), fields.GetBits(2, 4, 2), fields.GetBits(2, 2, 2) }, fields.GetBits(2, 0, 2) << 2 | fields.GetBits(3, 30, 2), fields.GetBits(3, 28, 2) };
                // The scalar ILU operations read x alone.
                const std::uint32_t ilu = fields.GetILU();
                if (ilu >= ILUReciprocal && ilu <= ILULogarithm)
                {
                    c.Swizzle = { c.Swizzle[0], c.Swizzle[0], c.Swizzle[0], c.Swizzle[0] };
                }
                return c;
            }
            }
        }

        /// Output registers by address (xemu's out_reg_name).
        enum Output : std::uint32_t
        {
            OutputPosition = 0,     ///< Position before clip conversion.
            OutputDiffuse = 3,      ///< Front-face diffuse color.
            OutputSpecular = 4,     ///< Front-face specular color.
            OutputFog = 5,          ///< Fog distance in x.
            OutputPointSize = 6,    ///< Vertex point size.
            OutputBackDiffuse = 7,  ///< Back-face diffuse color.
            OutputBackSpecular = 8, ///< Back-face specular color.
            OutputTexture0 = 9,     ///< First coordinate output for the texture stages.
            OutputTexture3 = 12     ///< Last coordinate output for the texture stages.
        };

        /// The fixed-function attributes (the NV2A's vertex attribute assignment).
        enum Attribute : std::uint32_t
        {
            AttributePosition = 0, ///< Vertex position before the composite transform.
            AttributeDiffuse = 3,  ///< Primary vertex color.
            AttributeSpecular = 4, ///< Secondary vertex color, also a possible source of fog distance.
            AttributeFog = 5,      ///< Explicit fog distance.
            AttributeTexture0 = 9  ///< First input in the range of texture coordinates.
        };

        /// Specializes the vertex stage for one program or fixed-function configuration.
        class VertexTranslator
        {
        public:
            /// Opens the vertex module with the supplied specialization state.
            ///
            /// @param shaderKey Key borrowed until translation completes.
            explicit VertexTranslator(const VertexShaderKey& shaderKey) :
                key(shaderKey),
                writer(spv::ExecutionModel::Vertex)
            {
            }

            /// Emits the vertex inputs, transform and output interface and finishes the module.
            ///
            /// @return Completed SPIR-V vertex module in word order.
            std::vector<std::uint32_t> Translate()
            {
                constants = writer.UniformBlock(UniformSet, VertexConstantsBinding, VertexConstants::Members, "VertexConstants");
                DeclareInputs();
                DeclareRegisters();
                if (key.Program)
                {
                    Program();
                }
                else
                {
                    FixedFunction();
                }
                WriteOutputs();
                return writer.Finish();
            }

        private:
            /// Supplies the initial value for zeroed registers.
            ///
            /// @return Float vector with four zero components.
            ShaderValue Zero4()
            {
                return writer.Constant({ 0.0f, 0.0f, 0.0f, 0.0f });
            }

            /// Reads a fixed transform constant.
            ///
            /// @param index Index within the transform register array.
            /// @return Four floats at the selected uniform slot.
            ShaderValue ConstantRegister(std::uint32_t index)
            {
                return writer.Member(constants, 0, index);
            }

            /// Fetches the attributes referenced by the shader, decoding arrays or reading inline uniform values.
            void DeclareInputs()
            {
                const std::uint16_t read = VertexShaderInputs(key);
                for (std::uint32_t i = 0; i < AttributeCount; i++)
                {
                    if ((read >> i & 1) == 0)
                    {
                        inputs[i] = writer.Constant({ 0.0f, 0.0f, 0.0f, 1.0f });
                        continue;
                    }
                    if ((key.ArrayInputs >> i & 1) == 0)
                    {
                        inputs[i] = writer.Member(constants, 1, i);
                        continue;
                    }
                    switch (key.Decode[i])
                    {
                    case AttributeDecode::Packed:
                        inputs[i] = Unpack(writer.Load(writer.Input(ScalarKind::UInt, 1, i), ScalarKind::UInt, 1));
                        break;
                    case AttributeDecode::ForceW1: {
                        const ShaderValue raw = writer.Load(writer.Input(ScalarKind::Float, 4, i), ScalarKind::Float, 4);
                        inputs[i] = writer.Compose({ writer.Swizzle(raw, { 0, 1, 2 }), writer.Constant(1.0f) });
                        break;
                    }
                    case AttributeDecode::Plain:
                        inputs[i] = writer.Load(writer.Input(ScalarKind::Float, 4, i), ScalarKind::Float, 4);
                        break;
                    }
                }
            }

            /// Decodes an NV2A CMP attribute.
            ///
            /// @param packed Word holding x in bits 0 to 10, y in 11 to 21 and z in 22 to 31.
            /// @return Signed normalized xyz components with w set to one.
            ShaderValue Unpack(ShaderValue packed)
            {
                const ShaderValue bits = writer.Bitcast(packed, ScalarKind::Int);
                auto field = [&](std::int32_t left, std::int32_t right)
                {
                    const ShaderValue shifted = left ? writer.Integer(spv::Op::OpShiftLeftLogical, bits, writer.ConstantInt(left)) : bits;
                    return writer.ConvertToFloat(writer.Integer(spv::Op::OpShiftRightArithmetic, shifted, writer.ConstantInt(right)));
                };
                const ShaderValue integers = writer.Compose({ field(21, 21), field(10, 21), field(0, 22) });
                const ShaderValue normalized = writer.Maximum(writer.Divide(integers, writer.Constant({ 1023.0f, 1023.0f, 511.0f })), writer.Constant(-1.0f));
                return writer.Compose({ normalized, writer.Constant(1.0f) });
            }

            /// Creates and initializes the temporary, output and address variables in main.
            void DeclareRegisters()
            {
                const ShaderValue zero = Zero4();
                const ShaderValue opaque = writer.Constant({ 0.0f, 0.0f, 0.0f, 1.0f });
                for (ID& temporary : temporaries)
                {
                    temporary = writer.Variable(ScalarKind::Float, 4, zero);
                }
                position = writer.Variable(ScalarKind::Float, 4, zero);
                diffuse = writer.Variable(ScalarKind::Float, 4, opaque);
                specular = writer.Variable(ScalarKind::Float, 4, zero);
                backDiffuse = writer.Variable(ScalarKind::Float, 4, opaque);
                backSpecular = writer.Variable(ScalarKind::Float, 4, zero);
                fog = writer.Variable(ScalarKind::Float, 4, zero);
                pointSize = writer.Variable(ScalarKind::Float, 4, writer.Constant({ 1.0f, 1.0f, 1.0f, 1.0f }));
                for (ID& texture : textures)
                {
                    texture = writer.Variable(ScalarKind::Float, 4, opaque);
                }
                address = writer.Variable(ScalarKind::Int, 1, writer.ConstantInt(0));
            }

            /// Resolves a temporary register, including the R12 alias for oPos.
            ///
            /// @param index Encoded temporary number.
            /// @return Position for R12, otherwise a temporary selected modulo twelve.
            ID Temporary(std::uint32_t index)
            {
                return index == 12 ? position : temporaries[index % 12];
            }

            /// Maps an output address to writable storage.
            ///
            /// @param outputAddress Low four bits of the output address.
            /// @return Register pointer ID, zero for an unsupported destination.
            ID OutputRegister(std::uint32_t outputAddress)
            {
                switch (outputAddress)
                {
                case OutputPosition:
                    return position;
                case OutputDiffuse:
                    return diffuse;
                case OutputSpecular:
                    return specular;
                case OutputFog:
                    return fog;
                case OutputPointSize:
                    return pointSize;
                case OutputBackDiffuse:
                    return backDiffuse;
                case OutputBackSpecular:
                    return backSpecular;
                default:
                    if (outputAddress >= OutputTexture0 && outputAddress <= OutputTexture3)
                    {
                        return textures[outputAddress - OutputTexture0];
                    }
                    return 0;
                }
            }

            /// Resolves an operand and applies its swizzle and sign. Relative constants are clamped to the
            /// register range.
            ///
            /// @param fields Instruction containing the source fields.
            /// @param which Operand A, B or C numbered from zero.
            /// @return Four input lanes, starting from zero for an unknown selector.
            ShaderValue Source(const Fields& fields, std::uint32_t which)
            {
                const Operand o = GetOperand(fields, which);
                ShaderValue base;
                switch (o.Mux)
                {
                case MuxTemporary:
                    base = writer.Load(Temporary(o.Register), ScalarKind::Float, 4);
                    break;
                case MuxInput:
                    base = inputs[fields.GetInput()];
                    break;
                case MuxConstant:
                    if (fields.IsRelative())
                    {
                        const ShaderValue relativeAddress = writer.Add(writer.Load(address, ScalarKind::Int, 1), writer.ConstantInt(static_cast<std::int32_t>(fields.GetConstant())));
                        const ShaderWriter::ID index = writer.GetBuilder().GLSL(writer.Type(ScalarKind::Int), GLSLstd450SClamp, { relativeAddress.ID, writer.ConstantInt(0).ID, writer.ConstantInt(ConstantRegisters - 1).ID });
                        base = writer.Member(constants, 0, ShaderValue{ index, ScalarKind::Int, 1 });
                    }
                    else
                    {
                        base = ConstantRegister(fields.GetConstant() % ConstantRegisters);
                    }
                    break;
                default:
                    base = Zero4();
                    break;
                }
                if (o.Swizzle != std::array<std::uint32_t, 4>{ 0, 1, 2, 3 })
                {
                    base = writer.Swizzle(base, o.Swizzle);
                }
                return o.Negate ? writer.Negate(base) : base;
            }

            /// Multiplies with the NV2A rule that a zero factor overrides infinity or NaN.
            ///
            /// @param a First factor.
            /// @param b Second factor.
            /// @return Component products with zero where either operand is zero.
            ShaderValue MultiplyGuarded(ShaderValue a, ShaderValue b)
            {
                const ShaderValue zero = Zero4();
                const ShaderValue eitherZero = writer.LogicalOr(writer.Compare(spv::Op::OpFOrdEqual, a, zero), writer.Compare(spv::Op::OpFOrdEqual, b, zero));
                return writer.Select(eitherZero, zero, writer.Multiply(a, b));
            }

            /// Bounds nonzero magnitudes between two to the powers of minus 64 and 64.
            ///
            /// @param v Value to restrict.
            /// @return Clamped magnitude with the original sign, or zero for zero.
            ShaderValue ClampMagnitude(ShaderValue v)
            {
                const ShaderValue magnitude = writer.Clamp(writer.Absolute(v), 5.42101e-20f, 1.84467e+19f);
                return writer.Multiply(writer.Extended(GLSLstd450FSign, v), magnitude);
            }

            /// Broadcasts one component across the register.
            ///
            /// @param scalar Value to replicate.
            /// @return Four copies of the scalar.
            ShaderValue Splat4(ShaderValue scalar)
            {
                return writer.Splat(scalar, 4);
            }

            /// Emits the vector half of an instruction before applying its write masks.
            ///
            /// @param op MAC opcode.
            /// @param a Decoded operand A.
            /// @param b Decoded operand B.
            /// @param c Decoded operand C.
            /// @return Four result lanes, zero for an unrecognized operation.
            ShaderValue MACResult(std::uint32_t op, ShaderValue a, ShaderValue b, ShaderValue c)
            {
                ShaderWriter& w = writer;
                switch (op)
                {
                case MACMove:
                case MACAddressLoad:
                    return a;
                case MACMultiply:
                    return MultiplyGuarded(a, b);
                case MACAdd:
                    return w.Add(a, c);
                case MACMultiplyAdd:
                    return w.Add(MultiplyGuarded(a, b), c);
                case MACDot3:
                    return Splat4(w.Dot(w.Swizzle(a, { 0, 1, 2 }), w.Swizzle(b, { 0, 1, 2 })));
                case MACDotHomogeneous:
                    return Splat4(w.Dot(w.Compose({ w.Swizzle(a, { 0, 1, 2 }), w.Constant(1.0f) }), b));
                case MACDot4:
                    return Splat4(w.Dot(a, b));
                case MACDistance:
                    return w.Compose({ w.Constant(1.0f), w.Multiply(w.Component(a, 1), w.Component(b, 1)), w.Component(a, 2), w.Component(b, 3) });
                case MACMinimum:
                    return w.Minimum(a, b);
                case MACMaximum:
                    return w.Maximum(a, b);
                case MACSetLess:
                    return w.ToFloat(w.Compare(spv::Op::OpFOrdLessThan, a, b));
                case MACSetGreaterEqual:
                    return w.ToFloat(w.Compare(spv::Op::OpFOrdGreaterThanEqual, a, b));
                default:
                    return Zero4();
                }
            }

            /// Emits the ILU half of an instruction before applying its write masks.
            ///
            /// @param op ILU opcode.
            /// @param c Decoded operand C.
            /// @return Four result lanes, zero for an unrecognized operation.
            ShaderValue ILUResult(std::uint32_t op, ShaderValue c)
            {
                ShaderWriter& w = writer;
                const ShaderValue x = w.Component(c, 0);
                const ShaderValue infinity = w.Constant(std::numeric_limits<float>::infinity());
                switch (op)
                {
                case ILUMove:
                    return c;
                case ILUReciprocal:
                    return Splat4(w.Divide(w.Constant(1.0f), x));
                case ILUReciprocalClamped:
                    return Splat4(ClampMagnitude(w.Divide(w.Constant(1.0f), x)));
                case ILUReciprocalSquareRoot:
                    return Splat4(w.Select(w.Compare(spv::Op::OpFOrdEqual, x, w.Constant(0.0f)), infinity, w.Extended(GLSLstd450InverseSqrt, w.Absolute(x))));
                case ILUExponent: {
                    const ShaderValue whole = w.Floor(x);
                    return w.Compose({ w.Exp2(whole), w.Subtract(x, whole), w.Exp2(x), w.Constant(1.0f) });
                }
                case ILULogarithm: {
                    const ShaderValue magnitude = w.Absolute(x);
                    const ShaderValue logarithm = w.Log2(magnitude);
                    const ShaderValue exponent = w.Floor(logarithm);
                    const ShaderValue result = w.Compose({ exponent, w.Divide(magnitude, w.Exp2(exponent)), logarithm, w.Constant(1.0f) });
                    const ShaderValue zeroResult = w.Compose({ w.Negate(infinity), w.Constant(1.0f), w.Negate(infinity), w.Constant(1.0f) });
                    return w.Select(w.Compare(spv::Op::OpFOrdEqual, magnitude, w.Constant(0.0f)), zeroResult, result);
                }
                case ILULight: {
                    // The power is clamped to 128 less 1/256.
                    constexpr float Cap = 127.99609375f;
                    const ShaderValue diffuseLevel = w.Maximum(w.Component(c, 0), w.Constant(0.0f));
                    const ShaderValue power = w.Clamp(w.Component(c, 3), -Cap, Cap);
                    const ShaderValue specularLevel = w.Exp2(w.Multiply(power, w.Log2(w.Maximum(w.Component(c, 1), w.Constant(0.0f)))));
                    const ShaderValue lit = w.Select(w.Compare(spv::Op::OpFOrdGreaterThan, diffuseLevel, w.Constant(0.0f)), specularLevel, w.Constant(0.0f));
                    return w.Compose({ w.Constant(1.0f), diffuseLevel, lit, w.Constant(1.0f) });
                }
                default:
                    return Zero4();
                }
            }

            /// Translates active vertex operations through the first final marker or the end of the supplied
            /// program.
            void Program()
            {
                for (const VertexInstruction& words : key.Instructions)
                {
                    const Fields fields{ words };
                    const std::uint32_t mac = fields.GetMAC();
                    const std::uint32_t ilu = fields.GetILU();
                    if (mac != MACNone || ilu != ILUNone)
                    {
                        Instruction(fields, mac, ilu);
                    }
                    if (fields.IsFinal())
                    {
                        break;
                    }
                }
            }

            /// Reads the MAC and ILU operands before either unit writes, then applies the paired register and
            /// output masks.
            ///
            /// @param fields Source and destination fields for the instruction.
            /// @param mac MAC operation, possibly disabled.
            /// @param ilu ILU operation, possibly disabled.
            void Instruction(const Fields& fields, std::uint32_t mac, std::uint32_t ilu)
            {
                const ShaderValue a = Source(fields, 0);
                const ShaderValue b = Source(fields, 1);
                const ShaderValue c = Source(fields, 2);
                ShaderValue macValue;
                ShaderValue iluValue;
                if (mac != MACNone)
                {
                    macValue = MACResult(mac, a, b, c);
                }
                if (ilu != ILUNone)
                {
                    iluValue = ILUResult(ilu, c);
                }
                const std::uint32_t target = fields.GetOutputRegister();
                if (mac == MACAddressLoad)
                {
                    const ShaderValue rounded = writer.Floor(writer.Add(writer.Component(macValue, 0), writer.Constant(0.001f)));
                    writer.Store(address, writer.ConvertToInt(rounded));
                }
                else if (mac != MACNone)
                {
                    // Paired with an ILU operation, the MAC's writes to R1 are lost.
                    const std::uint32_t mask = ilu != ILUNone && target == 1 ? 0 : fields.GetOutputMACMask();
                    if (target <= 12)
                    {
                        writer.StoreMasked(Temporary(target), macValue, mask);
                    }
                }
                if (ilu != ILUNone)
                {
                    // Paired with a MAC operation, the ILU writes R1.
                    const std::uint32_t iluTarget = mac != MACNone ? 1 : target;
                    if (iluTarget <= 12)
                    {
                        writer.StoreMasked(Temporary(iluTarget), iluValue, fields.GetOutputILUMask());
                    }
                }
                const std::uint32_t mask = fields.GetOutputMask();
                const bool fromILU = fields.IsOutputFromILU();
                if (mask && fields.IsOutputToRegister() && ((fromILU && ilu != ILUNone) || (!fromILU && mac != MACNone && mac != MACAddressLoad)))
                {
                    const std::uint32_t outputAddress = fields.GetOutputAddress() & 0xF;
                    if (const ID output = OutputRegister(outputAddress))
                    {
                        // oFog takes one lane per mask bit, from x.
                        const std::uint32_t lanes = outputAddress == OutputFog ? (0xFu << (4 - std::popcount(mask))) & 0xF : mask;
                        writer.StoreMasked(output, fromILU ? iluValue : macValue, lanes);
                    }
                }
            }

            /// Multiplies by four consecutive transform constant rows.
            ///
            /// @param vector Homogeneous vector to transform.
            /// @param firstRow Index of the matrix's first row.
            /// @return Vector of dot products in row order.
            ShaderValue Transform(ShaderValue vector, std::uint32_t firstRow)
            {
                return writer.Compose({ writer.Dot(vector, ConstantRegister(firstRow)), writer.Dot(vector, ConstantRegister(firstRow + 1)), writer.Dot(vector, ConstantRegister(firstRow + 2)), writer.Dot(vector, ConstantRegister(firstRow + 3)) });
            }

            /// Applies the composite and enabled texture matrices, passes through colors and computes the
            /// selected fog distance.
            void FixedFunction()
            {
                const ShaderValue inputPosition = inputs[AttributePosition];
                writer.Store(position, Transform(inputPosition, transform::CompositeMatrix));
                writer.Store(diffuse, inputs[AttributeDiffuse]);
                writer.Store(specular, inputs[AttributeSpecular]);
                writer.Store(backDiffuse, inputs[AttributeDiffuse]);
                writer.Store(backSpecular, inputs[AttributeSpecular]);
                for (std::uint32_t stage = 0; stage < TextureStages; stage++)
                {
                    ShaderValue coordinates = inputs[AttributeTexture0 + stage];
                    if (key.TextureMatrices >> stage & 1)
                    {
                        coordinates = Transform(coordinates, transform::TextureMatrix + stage * 8);
                    }
                    writer.Store(textures[stage], coordinates);
                }
                if (key.Fog == FogFunction::None)
                {
                    return;
                }
                ShaderValue distance;
                switch (key.FogFrom)
                {
                case FogSource::SpecularAlpha:
                    distance = writer.Component(inputs[AttributeSpecular], 3);
                    break;
                case FogSource::FogCoordinate:
                    distance = writer.Component(inputs[AttributeFog], 0);
                    break;
                case FogSource::Radial:
                case FogSource::Planar:
                case FogSource::AbsolutePlanar: {
                    const ShaderValue eye = Transform(inputPosition, transform::ModelViewMatrix);
                    if (key.FogFrom == FogSource::Radial)
                    {
                        const ShaderValue direction = writer.Swizzle(eye, { 0, 1, 2 });
                        distance = writer.Extended(GLSLstd450Sqrt, writer.Dot(direction, direction));
                    }
                    else
                    {
                        const ShaderValue plane = ConstantRegister(transform::FogPlane);
                        distance = writer.Add(writer.Dot(writer.Swizzle(plane, { 0, 1, 2 }), writer.Swizzle(eye, { 0, 1, 2 })), writer.Component(plane, 3));
                        if (key.FogFrom == FogSource::AbsolutePlanar)
                        {
                            distance = writer.Absolute(distance);
                        }
                    }
                    break;
                }
                }
                writer.Store(fog, writer.Splat(distance, 4));
            }

            /// Applies the selected fog function to oFog.x following xemu's vsh.c.
            ///
            /// @return Scalar factor before fragment-stage clamping, one when fog is disabled.
            ShaderValue FogFactor()
            {
                ShaderWriter& w = writer;
                if (key.Fog == FogFunction::None)
                {
                    return w.Constant(1.0f);
                }
                const ShaderValue distance = w.Component(w.Load(fog, ScalarKind::Float, 4), 0);
                const ShaderValue parameters = w.Member(constants, 3, 0u);
                const ShaderValue bias = w.Component(parameters, 0);
                const ShaderValue scale = w.Component(parameters, 1);
                ShaderValue factor;
                float limit = 0.0f;
                switch (key.Fog)
                {
                case FogFunction::Linear:
                case FogFunction::LinearAbsolute:
                    factor = w.Subtract(w.Add(bias, w.Multiply(distance, scale)), w.Constant(1.0f));
                    limit = 1.0f;
                    break;
                case FogFunction::Exponential:
                case FogFunction::ExponentialAbsolute:
                    factor = w.Subtract(w.Add(bias, w.Exp2(w.Multiply(w.Multiply(distance, scale), w.Constant(16.0f)))), w.Constant(1.5f));
                    limit = key.Fog == FogFunction::Exponential ? 1.0f : 0.0f;
                    break;
                default: {
                    const ShaderValue scaled = w.Multiply(distance, scale);
                    factor = w.Subtract(w.Add(bias, w.Exp2(w.Multiply(w.Negate(w.Multiply(scaled, scaled)), w.Constant(32.0f)))), w.Constant(1.5f));
                    break;
                }
                }
                if (key.Fog == FogFunction::LinearAbsolute || key.Fog == FogFunction::ExponentialAbsolute || key.Fog == FogFunction::ExponentialSquaredAbsolute)
                {
                    factor = w.Absolute(factor);
                }
                const ShaderValue limitValue = w.Constant(limit);
                factor = w.Select(w.IsNaN(factor), limitValue, factor);
                factor = w.Clamp(factor, -std::numeric_limits<float>::max(), std::numeric_limits<float>::max());
                return w.Select(w.IsInfinite(distance), limitValue, factor);
            }

            /// Converts NV2A screen coordinates to Vulkan clip space.
            ///
            /// A program leaves x and y in pixels and z in depth units, already divided by w. The fixed-function
            /// composite matrix leaves them undivided, before the viewport's offset.
            ///
            /// @return Homogeneous clip position with depth scaled to the surface range.
            ShaderValue ClipPosition()
            {
                ShaderWriter& w = writer;
                const ShaderValue screenPosition = w.Load(position, ScalarKind::Float, 4);
                const ShaderValue surface = w.Member(constants, 2, 0u);
                ShaderValue clipW = w.Component(screenPosition, 3);
                // w 0 is screen space, drawn as w 1.
                clipW = w.Select(w.Compare(spv::Op::OpFOrdEqual, clipW, w.Constant(0.0f)), w.Constant(1.0f), ClampMagnitude(clipW));
                ShaderValue screen = w.Swizzle(screenPosition, { 0, 1 });
                ShaderValue depth = w.Component(screenPosition, 2);
                if (key.Program)
                {
                    depth = w.Multiply(depth, clipW);
                }
                else
                {
                    const ShaderValue offset = w.Swizzle(ConstantRegister(transform::ViewportOffset), { 0, 1 });
                    screen = w.Add(w.Divide(screen, clipW), offset);
                }
                const ShaderValue size = w.Swizzle(surface, { 0, 1 });
                const ShaderValue normalized = w.Subtract(w.Divide(w.Multiply(screen, w.Constant(2.0f)), size), w.Constant(1.0f));
                const ShaderValue clipXY = w.Multiply(normalized, clipW);
                const ShaderValue clipZ = w.Multiply(depth, w.Component(surface, 2));
                return w.Compose({ clipXY, clipZ, clipW });
            }

            /// Writes position, unit point size, clamped colors, texture coordinates and fog to the common vertex
            /// interface.
            void WriteOutputs()
            {
                ShaderWriter& w = writer;
                const ShaderValue fogAmount = FogFactor();
                w.Store(w.BuiltInOutput(spv::BuiltIn::Position, ScalarKind::Float, 4), ClipPosition());
                w.Store(w.BuiltInOutput(spv::BuiltIn::PointSize, ScalarKind::Float, 1), w.Constant(1.0f));
                const bool flat = key.FlatShading;
                auto color = [&](ID source, std::uint32_t location)
                {
                    w.Store(w.Output(ScalarKind::Float, 4, location, flat), w.Clamp(w.Load(source, ScalarKind::Float, 4), 0.0f, 1.0f));
                };
                color(diffuse, DiffuseVarying);
                color(specular, SpecularVarying);
                color(backDiffuse, BackDiffuseVarying);
                color(backSpecular, BackSpecularVarying);
                for (std::uint32_t stage = 0; stage < TextureStages; stage++)
                {
                    w.Store(w.Output(ScalarKind::Float, 4, FirstTextureVarying + stage), w.Load(textures[stage], ScalarKind::Float, 4));
                }
                w.Store(w.Output(ScalarKind::Float, 4, FogVarying), w.Splat(fogAmount, 4));
            }

            const VertexShaderKey& key;                       ///< Borrowed vertex specialization state.
            ShaderWriter writer;                              ///< Builds the vertex module and owns the IDs used by this translation.
            ID constants = 0;                                 ///< Uniform block for transforms, inline attributes, target size and fog.
            std::array<ShaderValue, AttributeCount> inputs{}; ///< Decoded or inline values by attribute number.
            std::array<ID, 12> temporaries{};                 ///< Writable registers R0 through R11.
            ID position = 0;                                  ///< Position output, also readable through R12.
            ID diffuse = 0;                                   ///< Front-face primary color register.
            ID specular = 0;                                  ///< Front-face secondary color register.
            ID backDiffuse = 0;                               ///< Back-face primary color register.
            ID backSpecular = 0;                              ///< Back-face secondary color register.
            ID fog = 0;                                       ///< Register whose x component supplies fog distance.
            ID pointSize = 0;                                 ///< NV2A point size register, retained even though the generated shader emits unit size.
            std::array<ID, TextureStages> textures{};         ///< Coordinate outputs in texture stage order.
            ID address = 0;                                   ///< Signed offset for relative constant reads.
        };
    }

    std::size_t VertexShaderKeyHash::operator()(const VertexShaderKey& key) const noexcept
    {
        std::size_t hash = 0xCBF29CE484222325ull;
        auto mix = [&](std::uint64_t value)
        {
            hash = (hash ^ value) * 0x100000001B3ull;
        };
        mix(key.Program | key.FlatShading << 1 | static_cast<std::uint32_t>(key.Fog) << 2 | static_cast<std::uint32_t>(key.FogFrom) << 6 | static_cast<std::uint32_t>(key.TextureMatrices) << 10 | static_cast<std::uint64_t>(key.ArrayInputs) << 16);
        for (const AttributeDecode decode : key.Decode)
        {
            mix(static_cast<std::uint64_t>(decode));
        }
        for (const VertexInstruction& instruction : key.Instructions)
        {
            mix(static_cast<std::uint64_t>(instruction[0]) << 32 | instruction[1]);
            mix(static_cast<std::uint64_t>(instruction[2]) << 32 | instruction[3]);
        }
        return hash;
    }

    std::uint16_t VertexShaderInputs(const VertexShaderKey& key)
    {
        if (!key.Program)
        {
            std::uint16_t read = 1u << AttributePosition | 1u << AttributeDiffuse | 1u << AttributeSpecular | 0xFu << AttributeTexture0;
            if (key.Fog != FogFunction::None && key.FogFrom == FogSource::FogCoordinate)
            {
                read |= 1u << AttributeFog;
            }
            return read;
        }
        std::uint16_t read = 0;
        for (const VertexInstruction& words : key.Instructions)
        {
            const Fields fields{ words };
            if (fields.GetMAC() != MACNone || fields.GetILU() != ILUNone)
            {
                for (std::uint32_t which = 0; which < 3; which++)
                {
                    if (GetOperand(fields, which).Mux == MuxInput)
                    {
                        read |= static_cast<std::uint16_t>(1u << fields.GetInput());
                    }
                }
            }
            if (fields.IsFinal())
            {
                break;
            }
        }
        return read;
    }

    void VertexShaderKey::BeginProgram(std::span<const VertexInstruction> slots, std::uint32_t start)
    {
        const auto program = ProgramWords(slots, start);
        auto instructions = std::move(Instructions);
        instructions.assign(program.begin(), program.end());
        *this = { .Program = true, .Instructions = std::move(instructions) };
    }

    std::vector<VertexInstruction> VertexProgram(std::span<const VertexInstruction> slots, std::uint32_t start)
    {
        const auto program = ProgramWords(slots, start);
        return { program.begin(), program.end() };
    }

    std::vector<std::uint32_t> TranslateVertexShader(const VertexShaderKey& key)
    {
        return VertexTranslator(key).Translate();
    }
}
