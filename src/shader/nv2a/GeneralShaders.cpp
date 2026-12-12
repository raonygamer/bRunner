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
    namespace
    {
        using ID = ShaderWriter::ID;

        constexpr ScalarKind Float = ScalarKind::Float;
        constexpr ScalarKind UInt = ScalarKind::UInt;

        // Shared by both writers.
        class GeneralWriter
        {
        protected:
            explicit GeneralWriter(spv::ExecutionModel model) :
                m_Writer(model)
            {
            }

            ShaderValue zero4()
            {
                return m_Writer.constant({ 0.0f, 0.0f, 0.0f, 0.0f });
            }

            ShaderValue u(std::uint32_t value)
            {
                return m_Writer.constantUInt(value);
            }

            ShaderValue i(std::int32_t value)
            {
                return m_Writer.constantInt(value);
            }

            ShaderValue notEquals(ShaderValue value, std::uint32_t number)
            {
                return m_Writer.logicalNot(m_Writer.equals(value, number));
            }

            ShaderValue lessEqual(ShaderValue value, std::uint32_t number)
            {
                return m_Writer.compare(spv::Op::OpULessThanEqual, value, u(number));
            }

            ShaderValue all(std::initializer_list<ShaderValue> conditions)
            {
                ShaderValue result = *conditions.begin();
                for (auto it = conditions.begin() + 1; it != conditions.end(); ++it)
                {
                    result = m_Writer.logicalAnd(result, *it);
                }
                return result;
            }

            ShaderValue any(std::initializer_list<ShaderValue> conditions)
            {
                ShaderValue result = *conditions.begin();
                for (auto it = conditions.begin() + 1; it != conditions.end(); ++it)
                {
                    result = m_Writer.logicalOr(result, *it);
                }
                return result;
            }

            ShaderValue load4(ID pointer)
            {
                return m_Writer.load(pointer, Float, 4);
            }

            ShaderValue at(ID array, std::uint32_t index)
            {
                return load4(m_Writer.element(array, u(index)));
            }

            ShaderValue at(ID array, ShaderValue index)
            {
                return load4(m_Writer.element(array, index));
            }

            // Stores the components of value that a computed mask selects, x in bit 3.
            void storeMasked(ID pointer, ShaderValue value, ShaderValue mask)
            {
                value = m_Writer.resize(value, 4);
                const ShaderValue old = load4(pointer);
                std::array<ShaderValue, 4> lanes;
                for (std::uint32_t lane = 0; lane < 4; lane++)
                {
                    lanes[lane] = m_Writer.select(m_Writer.bitSet(mask, 3 - lane), m_Writer.component(value, lane), m_Writer.component(old, lane));
                }
                m_Writer.store(pointer, m_Writer.compose(lanes));
            }

            ShaderWriter m_Writer;
        };

        // The general vertex shader; see VertexTranslator.
        class GeneralVertexWriter : GeneralWriter
        {
        public:
            explicit GeneralVertexWriter(const GeneralVertexVariant& variant) :
                GeneralWriter(spv::ExecutionModel::Vertex),
                m_Variant(variant)
            {
            }

            std::vector<std::uint32_t> write()
            {
                constexpr std::array<std::uint32_t, 6> lengths = { ConstantRegisters, AttributeCount, 1, 1, 1, VertexProgramSlots };
                constexpr std::array<ScalarKind, 6> kinds = { Float, Float, Float, Float, UInt, UInt };
                m_Block = m_Writer.uniformBlock(UniformSet, VertexConstantsBinding, lengths, kinds, "GeneralVertexConstants");
                const ShaderValue flags = m_Writer.member(m_Block, 4, 0u);
                const ShaderValue bits = m_Writer.component(flags, 0);
                m_ArrayInputs = m_Writer.component(flags, 1);
                m_Count = m_Writer.bitcast(m_Writer.component(flags, 2), ScalarKind::Int);
                m_Decode = m_Writer.component(flags, 3);
                m_Program = m_Writer.bitSet(bits, 0);
                m_Fog = m_Writer.bits(bits, 4, 4);
                m_FogFrom = m_Writer.bits(bits, 8, 4);
                m_TextureMatrices = m_Writer.bits(bits, 12, 4);
                declareInputs();
                declareRegisters();
                m_Writer.ifElse(m_Program, [&]
                {
                    program();
                }, [&]
                {
                    fixedFunction();
                });
                writeOutputs();
                return m_Writer.finish();
            }

        private:
            static constexpr std::uint32_t Position = 12;
            // Output register a at Outputs + a; oPos is Position, which R12 reads.
            static constexpr std::uint32_t Outputs = 16;
            static constexpr std::uint32_t Registers = 32;

            ShaderValue constantRegister(std::uint32_t index)
            {
                return m_Writer.member(m_Block, 0, index);
            }

            ShaderValue input(std::uint32_t attribute)
            {
                return at(m_Inputs, attribute);
            }

            ShaderValue output(std::uint32_t address)
            {
                return at(m_Registers, address == 0 ? Position : Outputs + address);
            }

            void declareInputs()
            {
                m_Inputs = m_Writer.arrayVariable(AttributeCount, m_Writer.constant({ 0.0f, 0.0f, 0.0f, 1.0f }));
                for (std::uint32_t attribute = 0; attribute < AttributeCount; attribute++)
                {
                    const ShaderValue raw = m_Writer.load(m_Writer.input(Float, 4, attribute), Float, 4);
                    const ShaderValue decode = m_Writer.bits(m_Decode, attribute * 2, 2);
                    const ShaderValue packed = unpack(m_Writer.bitcast(m_Writer.component(raw, 0), UInt));
                    const ShaderValue forced = m_Writer.compose({ m_Writer.swizzle(raw, { 0, 1, 2 }), m_Writer.constant(1.0f) });
                    const ShaderValue decoded = m_Writer.select(m_Writer.equals(decode, static_cast<std::uint32_t>(AttributeDecode::Packed)), packed, m_Writer.select(m_Writer.equals(decode, static_cast<std::uint32_t>(AttributeDecode::ForceW1)), forced, raw));
                    const ShaderValue value = m_Writer.select(m_Writer.bitSet(m_ArrayInputs, attribute), decoded, m_Writer.member(m_Block, 1, attribute));
                    m_Writer.store(m_Writer.element(m_Inputs, u(attribute)), value);
                }
            }

            // VertexTranslator::unpack.
            ShaderValue unpack(ShaderValue packed)
            {
                const ShaderValue bits = m_Writer.bitcast(packed, ScalarKind::Int);
                auto field = [&](std::int32_t left, std::int32_t right)
                {
                    const ShaderValue shifted = left ? m_Writer.integer(spv::Op::OpShiftLeftLogical, bits, i(left)) : bits;
                    return m_Writer.convertToFloat(m_Writer.integer(spv::Op::OpShiftRightArithmetic, shifted, i(right)));
                };
                const ShaderValue integers = m_Writer.compose({ field(21, 21), field(10, 21), field(0, 22) });
                const ShaderValue normalized = m_Writer.maximum(m_Writer.divide(integers, m_Writer.constant({ 1023.0f, 1023.0f, 511.0f })), m_Writer.constant(-1.0f));
                return m_Writer.compose({ normalized, m_Writer.constant(1.0f) });
            }

            // VertexTranslator::declareRegisters.
            void declareRegisters()
            {
                m_Registers = m_Writer.arrayVariable(Registers, zero4());
                const ShaderValue opaque = m_Writer.constant({ 0.0f, 0.0f, 0.0f, 1.0f });
                for (const std::uint32_t address : { 3u, 7u, 9u, 10u, 11u, 12u })
                {
                    m_Writer.store(m_Writer.element(m_Registers, u(Outputs + address)), opaque);
                }
                m_Writer.store(m_Writer.element(m_Registers, u(Outputs + 6)), m_Writer.constant({ 1.0f, 1.0f, 1.0f, 1.0f }));
                m_Address = m_Writer.variable(ScalarKind::Int, 1, i(0));
            }

            // R12 reads back as oPos.
            ShaderValue temporaryIndex(ShaderValue index)
            {
                return m_Writer.select(m_Writer.equals(index, 12), u(Position), m_Writer.integer(spv::Op::OpUMod, index, u(12)));
            }

            // VertexTranslator::source and operand.
            ShaderValue source(const std::array<ShaderValue, 4>& words, std::uint32_t which, ShaderValue ilu)
            {
                ShaderValue negate;
                std::array<ShaderValue, 4> swizzle;
                ShaderValue reg;
                ShaderValue mux;
                switch (which)
                {
                case 0:
                    negate = m_Writer.bitSet(words[1], 8);
                    swizzle = { m_Writer.bits(words[1], 6, 2), m_Writer.bits(words[1], 4, 2), m_Writer.bits(words[1], 2, 2), m_Writer.bits(words[1], 0, 2) };
                    reg = m_Writer.bits(words[2], 28, 4);
                    mux = m_Writer.bits(words[2], 26, 2);
                    break;
                case 1:
                    negate = m_Writer.bitSet(words[2], 25);
                    swizzle = { m_Writer.bits(words[2], 23, 2), m_Writer.bits(words[2], 21, 2), m_Writer.bits(words[2], 19, 2), m_Writer.bits(words[2], 17, 2) };
                    reg = m_Writer.bits(words[2], 13, 4);
                    mux = m_Writer.bits(words[2], 11, 2);
                    break;
                default: {
                    negate = m_Writer.bitSet(words[2], 10);
                    swizzle = { m_Writer.bits(words[2], 8, 2), m_Writer.bits(words[2], 6, 2), m_Writer.bits(words[2], 4, 2), m_Writer.bits(words[2], 2, 2) };
                    reg = m_Writer.integer(spv::Op::OpBitwiseOr, m_Writer.integer(spv::Op::OpShiftLeftLogical, m_Writer.bits(words[2], 0, 2), u(2)), m_Writer.bits(words[3], 30, 2));
                    mux = m_Writer.bits(words[3], 28, 2);
                    // The scalar ILU operations read x alone.
                    const ShaderValue scalar = m_Writer.logicalAnd(m_Writer.compare(spv::Op::OpUGreaterThanEqual, ilu, u(2)), lessEqual(ilu, 6));
                    for (std::uint32_t lane = 1; lane < 4; lane++)
                    {
                        swizzle[lane] = m_Writer.select(scalar, swizzle[0], swizzle[lane]);
                    }
                    break;
                }
                }
                const ShaderValue temporary = at(m_Registers, temporaryIndex(reg));
                const ShaderValue attribute = at(m_Inputs, m_Writer.bits(words[1], 9, 4));
                const ShaderValue constant = m_Writer.bitcast(m_Writer.bits(words[1], 13, 8), ScalarKind::Int);
                const ShaderValue address = m_Writer.add(m_Writer.load(m_Address, ScalarKind::Int, 1), constant);
                const ID clampedID = m_Writer.builder().glsl(m_Writer.type(ScalarKind::Int), GLSLstd450SClamp, { address.ID, i(0).ID, i(ConstantRegisters - 1).ID });
                const ShaderValue clamped{ clampedID, ScalarKind::Int, 1 };
                const ShaderValue absolute = m_Writer.integer(spv::Op::OpSMod, constant, i(ConstantRegisters));
                const ShaderValue index = m_Writer.select(m_Writer.bitSet(words[3], 1), clamped, absolute);
                const ShaderValue constantValue = m_Writer.member(m_Block, 0, index);
                const ShaderValue base = m_Writer.select(m_Writer.equals(mux, 1), temporary, m_Writer.select(m_Writer.equals(mux, 2), attribute, m_Writer.select(m_Writer.equals(mux, 3), constantValue, zero4())));
                const ShaderValue swizzled = m_Writer.compose({ m_Writer.componentAt(base, swizzle[0]), m_Writer.componentAt(base, swizzle[1]), m_Writer.componentAt(base, swizzle[2]), m_Writer.componentAt(base, swizzle[3]) });
                return m_Writer.select(negate, m_Writer.negate(swizzled), swizzled);
            }

            ShaderValue multiplyGuarded(ShaderValue a, ShaderValue b)
            {
                const ShaderValue zero = zero4();
                const ShaderValue eitherZero = m_Writer.logicalOr(m_Writer.compare(spv::Op::OpFOrdEqual, a, zero), m_Writer.compare(spv::Op::OpFOrdEqual, b, zero));
                return m_Writer.select(eitherZero, zero, m_Writer.multiply(a, b));
            }

            ShaderValue clampMagnitude(ShaderValue v)
            {
                const ShaderValue magnitude = m_Writer.clamp(m_Writer.absolute(v), 5.42101e-20f, 1.84467e+19f);
                return m_Writer.multiply(m_Writer.extended(GLSLstd450FSign, v), magnitude);
            }

            // VertexTranslator::macResult, operation by operation.
            void macResult(ID result, ShaderValue op, ShaderValue a, ShaderValue b, ShaderValue c)
            {
                const auto when = [&](std::initializer_list<std::uint32_t> ops, auto&& value)
                {
                    ShaderValue condition = m_Writer.constantBool(false);
                    for (const std::uint32_t number : ops)
                    {
                        condition = m_Writer.logicalOr(condition, m_Writer.equals(op, number));
                    }
                    m_Writer.ifThen(condition, [&]
                    {
                        m_Writer.store(result, value());
                    });
                };
                when({ 1, 13 }, [&]
                {
                    return a;
                });
                when({ 2 }, [&]
                {
                    return multiplyGuarded(a, b);
                });
                when({ 3 }, [&]
                {
                    return m_Writer.add(a, c);
                });
                when({ 4 }, [&]
                {
                    return m_Writer.add(multiplyGuarded(a, b), c);
                });
                when({ 5 }, [&]
                {
                    return m_Writer.splat(m_Writer.dot(m_Writer.swizzle(a, { 0, 1, 2 }), m_Writer.swizzle(b, { 0, 1, 2 })), 4);
                });
                when({ 6 }, [&]
                {
                    return m_Writer.splat(m_Writer.dot(m_Writer.compose({ m_Writer.swizzle(a, { 0, 1, 2 }), m_Writer.constant(1.0f) }), b), 4);
                });
                when({ 7 }, [&]
                {
                    return m_Writer.splat(m_Writer.dot(a, b), 4);
                });
                when({ 8 }, [&]
                {
                    return m_Writer.compose({ m_Writer.constant(1.0f), m_Writer.multiply(m_Writer.component(a, 1), m_Writer.component(b, 1)), m_Writer.component(a, 2), m_Writer.component(b, 3) });
                });
                when({ 9 }, [&]
                {
                    return m_Writer.minimum(a, b);
                });
                when({ 10 }, [&]
                {
                    return m_Writer.maximum(a, b);
                });
                when({ 11 }, [&]
                {
                    return m_Writer.toFloat(m_Writer.compare(spv::Op::OpFOrdLessThan, a, b));
                });
                when({ 12 }, [&]
                {
                    return m_Writer.toFloat(m_Writer.compare(spv::Op::OpFOrdGreaterThanEqual, a, b));
                });
            }

            // VertexTranslator::iluResult.
            void iluResult(ID result, ShaderValue op, ShaderValue c)
            {
                const ShaderValue x = m_Writer.component(c, 0);
                const ShaderValue infinity = m_Writer.constant(std::numeric_limits<float>::infinity());
                const auto when = [&](std::uint32_t number, auto&& value)
                {
                    m_Writer.ifThen(m_Writer.equals(op, number), [&]
                    {
                        m_Writer.store(result, value());
                    });
                };
                when(1, [&]
                {
                    return c;
                });
                when(2, [&]
                {
                    return m_Writer.splat(m_Writer.divide(m_Writer.constant(1.0f), x), 4);
                });
                when(3, [&]
                {
                    return m_Writer.splat(clampMagnitude(m_Writer.divide(m_Writer.constant(1.0f), x)), 4);
                });
                when(4, [&]
                {
                    return m_Writer.splat(m_Writer.select(m_Writer.compare(spv::Op::OpFOrdEqual, x, m_Writer.constant(0.0f)), infinity, m_Writer.extended(GLSLstd450InverseSqrt, m_Writer.absolute(x))), 4);
                });
                when(5, [&]
                {
                    const ShaderValue whole = m_Writer.floor(x);
                    return m_Writer.compose({ m_Writer.exp2(whole), m_Writer.subtract(x, whole), m_Writer.exp2(x), m_Writer.constant(1.0f) });
                });
                when(6, [&]
                {
                    const ShaderValue magnitude = m_Writer.absolute(x);
                    const ShaderValue logarithm = m_Writer.log2(magnitude);
                    const ShaderValue exponent = m_Writer.floor(logarithm);
                    const ShaderValue value = m_Writer.compose({ exponent, m_Writer.divide(magnitude, m_Writer.exp2(exponent)), logarithm, m_Writer.constant(1.0f) });
                    const ShaderValue zeroValue = m_Writer.compose({ m_Writer.negate(infinity), m_Writer.constant(1.0f), m_Writer.negate(infinity), m_Writer.constant(1.0f) });
                    return m_Writer.select(m_Writer.compare(spv::Op::OpFOrdEqual, magnitude, m_Writer.constant(0.0f)), zeroValue, value);
                });
                when(7, [&]
                {
                    constexpr float cap = 127.99609375f;
                    const ShaderValue diffuse = m_Writer.maximum(m_Writer.component(c, 0), m_Writer.constant(0.0f));
                    const ShaderValue power = m_Writer.clamp(m_Writer.component(c, 3), -cap, cap);
                    const ShaderValue specular = m_Writer.exp2(m_Writer.multiply(power, m_Writer.log2(m_Writer.maximum(m_Writer.component(c, 1), m_Writer.constant(0.0f)))));
                    const ShaderValue lit = m_Writer.select(m_Writer.compare(spv::Op::OpFOrdGreaterThan, diffuse, m_Writer.constant(0.0f)), specular, m_Writer.constant(0.0f));
                    return m_Writer.compose({ m_Writer.constant(1.0f), diffuse, lit, m_Writer.constant(1.0f) });
                });
            }

            // VertexTranslator::program; the instructions end at the final one.
            void program()
            {
                m_Writer.loop(m_Count, [&](ShaderValue index)
                {
                    const ShaderValue instruction = m_Writer.member(m_Block, 5, index);
                    const std::array<ShaderValue, 4> words{ m_Writer.component(instruction, 0), m_Writer.component(instruction, 1), m_Writer.component(instruction, 2), m_Writer.component(instruction, 3) };
                    const ShaderValue mac = m_Writer.bits(words[1], 21, 4);
                    const ShaderValue ilu = m_Writer.bits(words[1], 25, 3);
                    m_Writer.ifThen(m_Writer.logicalOr(notEquals(mac, 0), notEquals(ilu, 0)), [&]
                    {
                        execute(words, mac, ilu);
                    });
                });
            }

            // VertexTranslator::instruction.
            void execute(const std::array<ShaderValue, 4>& words, ShaderValue mac, ShaderValue ilu)
            {
                const ShaderValue a = source(words, 0, ilu);
                const ShaderValue b = source(words, 1, ilu);
                const ShaderValue c = source(words, 2, ilu);
                const ID macVariable = m_Writer.variable(Float, 4, zero4());
                const ID iluVariable = m_Writer.variable(Float, 4, zero4());
                macResult(macVariable, mac, a, b, c);
                iluResult(iluVariable, ilu, c);
                const ShaderValue macValue = load4(macVariable);
                const ShaderValue iluValue = load4(iluVariable);
                const ShaderValue target = m_Writer.bits(words[3], 20, 4);
                const ShaderValue macActive = notEquals(mac, 0);
                const ShaderValue iluActive = notEquals(ilu, 0);
                const ShaderValue addressLoad = m_Writer.equals(mac, 13);
                m_Writer.ifThen(addressLoad, [&]
                {
                    const ShaderValue rounded = m_Writer.floor(m_Writer.add(m_Writer.component(macValue, 0), m_Writer.constant(0.001f)));
                    m_Writer.store(m_Address, m_Writer.convertToInt(rounded));
                });
                // Paired with an ILU operation, the MAC's writes to R1 are lost.
                const ShaderValue macMask = m_Writer.select(m_Writer.logicalAnd(iluActive, m_Writer.equals(target, 1)), u(0), m_Writer.bits(words[3], 24, 4));
                m_Writer.ifThen(all({ macActive, m_Writer.logicalNot(addressLoad), lessEqual(target, 12) }), [&]
                {
                    storeMasked(m_Writer.element(m_Registers, temporaryIndex(target)), macValue, macMask);
                });
                // Paired with a MAC operation, the ILU writes R1.
                const ShaderValue iluTarget = m_Writer.select(macActive, u(1), target);
                m_Writer.ifThen(m_Writer.logicalAnd(iluActive, lessEqual(iluTarget, 12)), [&]
                {
                    storeMasked(m_Writer.element(m_Registers, temporaryIndex(iluTarget)), iluValue, m_Writer.bits(words[3], 16, 4));
                });
                const ShaderValue mask = m_Writer.bits(words[3], 12, 4);
                const ShaderValue fromILU = m_Writer.bitSet(words[3], 2);
                const ShaderValue written = m_Writer.logicalOr(m_Writer.logicalAnd(fromILU, iluActive), all({ m_Writer.logicalNot(fromILU), macActive, m_Writer.logicalNot(addressLoad) }));
                const ShaderValue address = m_Writer.bits(words[3], 3, 4);
                const ShaderValue known = m_Writer.logicalOr(m_Writer.equals(address, 0), m_Writer.logicalAnd(m_Writer.compare(spv::Op::OpUGreaterThanEqual, address, u(3)), lessEqual(address, 12)));
                m_Writer.ifThen(all({ notEquals(mask, 0), m_Writer.bitSet(words[3], 11), written, known }), [&]
                {
                    // oFog takes one lane per mask bit, from x.
                    const ShaderValue count{ m_Writer.builder().op(spv::Op::OpBitCount, m_Writer.type(UInt), { mask.ID }), UInt, 1 };
                    const ShaderValue fogLanes = m_Writer.integer(spv::Op::OpBitwiseAnd, m_Writer.integer(spv::Op::OpShiftLeftLogical, u(0xF), m_Writer.subtract(u(4), count)), u(0xF));
                    const ShaderValue lanes = m_Writer.select(m_Writer.equals(address, 5), fogLanes, mask);
                    const ShaderValue slot = m_Writer.select(m_Writer.equals(address, 0), u(Position), m_Writer.add(address, u(Outputs)));
                    storeMasked(m_Writer.element(m_Registers, slot), m_Writer.select(fromILU, iluValue, macValue), lanes);
                });
            }

            ShaderValue transform(ShaderValue vector, std::uint32_t firstRow)
            {
                return m_Writer.compose({ m_Writer.dot(vector, constantRegister(firstRow)), m_Writer.dot(vector, constantRegister(firstRow + 1)), m_Writer.dot(vector, constantRegister(firstRow + 2)), m_Writer.dot(vector, constantRegister(firstRow + 3)) });
            }

            void setOutput(std::uint32_t address, ShaderValue value)
            {
                m_Writer.store(m_Writer.element(m_Registers, u(address == 0 ? Position : Outputs + address)), value);
            }

            // VertexTranslator::fixedFunction.
            void fixedFunction()
            {
                const ShaderValue position = input(0);
                setOutput(0, transform(position, transform::CompositeMatrix));
                setOutput(3, input(3));
                setOutput(4, input(4));
                setOutput(7, input(3));
                setOutput(8, input(4));
                for (std::uint32_t stage = 0; stage < TextureStages; stage++)
                {
                    const ShaderValue coordinates = input(9 + stage);
                    setOutput(9 + stage, m_Writer.select(m_Writer.bitSet(m_TextureMatrices, stage), transform(coordinates, transform::TextureMatrix + stage * 8), coordinates));
                }
                m_Writer.ifThen(notEquals(m_Fog, static_cast<std::uint32_t>(FogFunction::None)), [&]
                {
                    const ShaderValue eye = transform(position, transform::ModelViewMatrix);
                    const ShaderValue direction = m_Writer.swizzle(eye, { 0, 1, 2 });
                    const ShaderValue radial = m_Writer.extended(GLSLstd450Sqrt, m_Writer.dot(direction, direction));
                    const ShaderValue plane = constantRegister(transform::FogPlane);
                    const ShaderValue planar = m_Writer.add(m_Writer.dot(m_Writer.swizzle(plane, { 0, 1, 2 }), direction), m_Writer.component(plane, 3));
                    const auto from = [&](FogSource source)
                    {
                        return m_Writer.equals(m_FogFrom, static_cast<std::uint32_t>(source));
                    };
                    ShaderValue distance = m_Writer.component(input(4), 3);
                    distance = m_Writer.select(from(FogSource::FogCoordinate), m_Writer.component(input(5), 0), distance);
                    distance = m_Writer.select(from(FogSource::Radial), radial, distance);
                    distance = m_Writer.select(from(FogSource::Planar), planar, distance);
                    distance = m_Writer.select(from(FogSource::AbsolutePlanar), m_Writer.absolute(planar), distance);
                    setOutput(5, m_Writer.splat(distance, 4));
                });
            }

            // VertexTranslator::fogFactor.
            ShaderValue fogFactor()
            {
                const auto is = [&](FogFunction function)
                {
                    return m_Writer.equals(m_Fog, static_cast<std::uint32_t>(function));
                };
                const ShaderValue distance = m_Writer.component(output(5), 0);
                const ShaderValue parameters = m_Writer.member(m_Block, 3, 0u);
                const ShaderValue bias = m_Writer.component(parameters, 0);
                const ShaderValue scale = m_Writer.component(parameters, 1);
                const ShaderValue linear = m_Writer.subtract(m_Writer.add(bias, m_Writer.multiply(distance, scale)), m_Writer.constant(1.0f));
                const ShaderValue exponential = m_Writer.subtract(m_Writer.add(bias, m_Writer.exp2(m_Writer.multiply(m_Writer.multiply(distance, scale), m_Writer.constant(16.0f)))), m_Writer.constant(1.5f));
                const ShaderValue scaled = m_Writer.multiply(distance, scale);
                const ShaderValue squared = m_Writer.subtract(m_Writer.add(bias, m_Writer.exp2(m_Writer.multiply(m_Writer.negate(m_Writer.multiply(scaled, scaled)), m_Writer.constant(32.0f)))), m_Writer.constant(1.5f));
                const ShaderValue isLinear = m_Writer.logicalOr(is(FogFunction::Linear), is(FogFunction::LinearAbsolute));
                const ShaderValue isExponential = m_Writer.logicalOr(is(FogFunction::Exponential), is(FogFunction::ExponentialAbsolute));
                ShaderValue factor = m_Writer.select(isLinear, linear, m_Writer.select(isExponential, exponential, squared));
                const ShaderValue absolute = any({ is(FogFunction::LinearAbsolute), is(FogFunction::ExponentialAbsolute), is(FogFunction::ExponentialSquaredAbsolute) });
                factor = m_Writer.select(absolute, m_Writer.absolute(factor), factor);
                const ShaderValue limit = m_Writer.select(m_Writer.logicalOr(isLinear, is(FogFunction::Exponential)), m_Writer.constant(1.0f), m_Writer.constant(0.0f));
                factor = m_Writer.select(m_Writer.isNaN(factor), limit, factor);
                factor = m_Writer.clamp(factor, -std::numeric_limits<float>::max(), std::numeric_limits<float>::max());
                factor = m_Writer.select(m_Writer.isInfinite(distance), limit, factor);
                return m_Writer.select(is(FogFunction::None), m_Writer.constant(1.0f), factor);
            }

            // VertexTranslator::clipPosition.
            ShaderValue clipPosition()
            {
                const ShaderValue position = output(0);
                const ShaderValue surface = m_Writer.member(m_Block, 2, 0u);
                ShaderValue clipW = m_Writer.component(position, 3);
                clipW = m_Writer.select(m_Writer.compare(spv::Op::OpFOrdEqual, clipW, m_Writer.constant(0.0f)), m_Writer.constant(1.0f), clampMagnitude(clipW));
                const ShaderValue screenXY = m_Writer.swizzle(position, { 0, 1 });
                const ShaderValue depthZ = m_Writer.component(position, 2);
                const ShaderValue offset = m_Writer.swizzle(constantRegister(transform::ViewportOffset), { 0, 1 });
                const ShaderValue screen = m_Writer.select(m_Program, screenXY, m_Writer.add(m_Writer.divide(screenXY, clipW), offset));
                const ShaderValue depth = m_Writer.select(m_Program, m_Writer.multiply(depthZ, clipW), depthZ);
                const ShaderValue size = m_Writer.swizzle(surface, { 0, 1 });
                const ShaderValue normalized = m_Writer.subtract(m_Writer.divide(m_Writer.multiply(screen, m_Writer.constant(2.0f)), size), m_Writer.constant(1.0f));
                const ShaderValue clipXY = m_Writer.multiply(normalized, clipW);
                const ShaderValue clipZ = m_Writer.multiply(depth, m_Writer.component(surface, 2));
                return m_Writer.compose({ clipXY, clipZ, clipW });
            }

            // VertexTranslator::writeOutputs.
            void writeOutputs()
            {
                const ShaderValue fog = fogFactor();
                m_Writer.store(m_Writer.builtInOutput(spv::BuiltIn::Position, Float, 4), clipPosition());
                m_Writer.store(m_Writer.builtInOutput(spv::BuiltIn::PointSize, Float, 1), m_Writer.constant(1.0f));
                const bool flat = m_Variant.FlatShading;
                const auto color = [&](std::uint32_t address, std::uint32_t location)
                {
                    m_Writer.store(m_Writer.output(Float, 4, location, flat), m_Writer.clamp(output(address), 0.0f, 1.0f));
                };
                color(3, DiffuseVarying);
                color(4, SpecularVarying);
                color(7, BackDiffuseVarying);
                color(8, BackSpecularVarying);
                for (std::uint32_t stage = 0; stage < TextureStages; stage++)
                {
                    m_Writer.store(m_Writer.output(Float, 4, FirstTextureVarying + stage), output(9 + stage));
                }
                m_Writer.store(m_Writer.output(Float, 4, FogVarying), m_Writer.splat(fog, 4));
            }

            GeneralVertexVariant m_Variant;
            ID m_Block = 0;
            ShaderValue m_ArrayInputs;
            ShaderValue m_Count;
            ShaderValue m_Decode;
            ShaderValue m_Program;
            ShaderValue m_Fog;
            ShaderValue m_FogFrom;
            ShaderValue m_TextureMatrices;
            ID m_Inputs = 0;
            ID m_Registers = 0;
            ID m_Address = 0;
        };

        // The general fragment shader; see FragmentTranslator.
        class GeneralFragmentWriter : GeneralWriter
        {
        public:
            explicit GeneralFragmentWriter(const GeneralFragmentVariant& variant) :
                GeneralWriter(spv::ExecutionModel::Fragment),
                m_Variant(variant)
            {
            }

            std::vector<std::uint32_t> write()
            {
                constexpr std::array<std::uint32_t, 13> lengths = { CombinerStages, CombinerStages, 2, 1, 1, TextureStages, TextureStages, TextureStages, TextureStages, TextureStages, CombinerStages, 1, 1 };
                constexpr std::array<ScalarKind, 13> kinds = { Float, Float, Float, Float, Float, Float, Float, Float, Float, Float, UInt, UInt, UInt };
                m_Block = m_Writer.uniformBlock(UniformSet, FragmentConstantsBinding, lengths, kinds, "GeneralFragmentConstants");
                const ShaderValue control = m_Writer.member(m_Block, 11, 0u);
                m_CombinerControl = m_Writer.component(control, 0);
                m_FinalInputs0 = m_Writer.component(control, 1);
                m_FinalInputs1 = m_Writer.component(control, 2);
                m_StageProgram = m_Writer.component(control, 3);
                const ShaderValue stages = m_Writer.member(m_Block, 12, 0u);
                m_OtherStageInput = m_Writer.component(stages, 0);
                m_DotMapping = m_Writer.component(stages, 1);
                m_ClipPlaneMode = m_Writer.component(stages, 2);
                m_Flags = m_Writer.component(stages, 3);
                for (std::uint32_t stage = 0; stage < TextureStages; stage++)
                {
                    m_Samplers[stage] = m_Writer.sampler(TextureSet, FirstTextureBinding + stage, dimension(stage));
                    m_Dot[stage] = m_Writer.variable(Float, 1, m_Writer.constant(0.0f));
                }
                m_Registers = m_Writer.arrayVariable(Registers, zero4());
                declareInputs();
                for (std::uint32_t stage = 0; stage < TextureStages; stage++)
                {
                    fetch(stage);
                }
                for (std::uint32_t stage = 0; stage < TextureStages; stage++)
                {
                    const ShaderValue kill = all({ m_Writer.bitSet(m_Flags, stage), samples(mode(stage)), m_Writer.compare(spv::Op::OpFOrdEqual, m_Writer.component(texture(stage), 3), m_Writer.constant(0.0f)) });
                    m_Writer.discardIf(kill);
                }
                const ShaderValue spareAlpha = m_Writer.select(notEquals(mode(0), 0), m_Writer.component(texture(0), 3), m_Writer.constant(1.0f));
                set(Spare0, m_Writer.compose({ m_Writer.constant({ 0.0f, 0.0f, 0.0f }), spareAlpha }));
                const ShaderValue stageCount = m_Writer.bitcast(ShaderValue{ m_Writer.builder().glsl(m_Writer.type(UInt), GLSLstd450UMin, { m_Writer.bits(m_CombinerControl, 0, 8).ID, u(CombinerStages).ID }), UInt, 1 }, ScalarKind::Int);
                m_Writer.loop(stageCount, [&](ShaderValue stage)
                {
                    combinerStage(m_Writer.bitcast(stage, UInt));
                });
                const ShaderValue color = finalCombiner();
                m_Writer.ifThen(m_Writer.bitSet(m_Flags, 8), [&]
                {
                    alphaTest(m_Writer.component(color, 3));
                });
                m_Writer.store(m_Writer.output(Float, 4, 0), color);
                return m_Writer.finish();
            }

        private:
            // The combiner registers by number; the texture registers hold the stages'
            // texels.
            static constexpr std::uint32_t Registers = 16;
            static constexpr std::uint32_t Factor0 = 0x1;
            static constexpr std::uint32_t Factor1 = 0x2;
            static constexpr std::uint32_t Fog = 0x3;
            static constexpr std::uint32_t Diffuse = 0x4;
            static constexpr std::uint32_t Specular = 0x5;
            static constexpr std::uint32_t Texture0 = 0x8;
            static constexpr std::uint32_t Spare0 = 0xC;
            static constexpr std::uint32_t Sum = 0xE;
            static constexpr std::uint32_t Product = 0xF;

            spv::Dim dimension(std::uint32_t stage) const
            {
                switch (m_Variant.Dimensions[stage])
                {
                case TextureKind::Cube:
                    return spv::Dim::Cube;
                case TextureKind::Volume:
                    return spv::Dim::Dim3D;
                default:
                    return spv::Dim::Dim2D;
                }
            }

            ShaderValue mode(std::uint32_t stage)
            {
                return m_Writer.bits(m_StageProgram, stage * 5, 5);
            }

            ShaderValue kind(std::uint32_t stage)
            {
                return m_Writer.bits(m_Flags, 16 + stage * 2, 2);
            }

            // stageSamples.
            ShaderValue samples(ShaderValue stageMode)
            {
                return m_Writer.logicalNot(any({ m_Writer.equals(stageMode, 0x00), m_Writer.equals(stageMode, 0x04), m_Writer.equals(stageMode, 0x05), m_Writer.equals(stageMode, 0x0A), m_Writer.equals(stageMode, 0x11) }));
            }

            ShaderValue reg(std::uint32_t number)
            {
                return at(m_Registers, number);
            }

            void set(std::uint32_t number, ShaderValue value)
            {
                m_Writer.store(m_Writer.element(m_Registers, u(number)), value);
            }

            ShaderValue texture(std::uint32_t stage)
            {
                return reg(Texture0 + stage);
            }

            ShaderValue texture(ShaderValue stage)
            {
                return at(m_Registers, m_Writer.add(stage, u(Texture0)));
            }

            // FragmentTranslator::declareInputs.
            void declareInputs()
            {
                const bool flat = m_Variant.FlatShading;
                const auto load = [&](std::uint32_t location, bool flatColor)
                {
                    return m_Writer.load(m_Writer.input(Float, 4, location, flatColor), Float, 4);
                };
                const ShaderValue diffuse = load(DiffuseVarying, flat);
                const ShaderValue specular = load(SpecularVarying, flat);
                const ShaderValue backDiffuse = load(BackDiffuseVarying, flat);
                const ShaderValue backSpecular = load(BackSpecularVarying, flat);
                for (std::uint32_t stage = 0; stage < TextureStages; stage++)
                {
                    m_Coordinates[stage] = load(FirstTextureVarying + stage, false);
                }
                const ShaderValue fog = m_Writer.component(load(FogVarying, false), 0);
                const ShaderValue front = m_Writer.load(m_Writer.builtInInput(spv::BuiltIn::FrontFacing, ScalarKind::Bool, 1), ScalarKind::Bool, 1);
                const ShaderValue back = m_Writer.logicalAnd(m_Writer.bitSet(m_Flags, 12), m_Writer.logicalNot(front));
                set(Diffuse, m_Writer.select(back, backDiffuse, diffuse));
                set(Specular, m_Writer.select(back, backSpecular, specular));
                const ShaderValue fogColor = m_Writer.member(m_Block, 3, 0u);
                set(Fog, m_Writer.compose({ m_Writer.swizzle(fogColor, { 0, 1, 2 }), m_Writer.clamp(fog, 0.0f, 1.0f) }));
            }

            // FragmentTranslator::sample2D: no texture reads as opaque black.
            ShaderValue sample2D(std::uint32_t stage, ShaderValue coordinates)
            {
                switch (m_Variant.Dimensions[stage])
                {
                case TextureKind::Cube:
                    return m_Writer.sample(m_Samplers[stage], spv::Dim::Cube, m_Writer.compose({ coordinates, m_Writer.constant(1.0f) }));
                case TextureKind::Volume:
                    return m_Writer.sample(m_Samplers[stage], spv::Dim::Dim3D, m_Writer.compose({ coordinates, m_Writer.constant(0.0f) }));
                default:
                    break;
                }
                const ShaderValue scale = m_Writer.swizzle(m_Writer.member(m_Block, 5, stage), { 0, 1 });
                const ShaderValue scaled = m_Writer.select(m_Writer.equals(kind(stage), 2), m_Writer.multiply(coordinates, scale), coordinates);
                // TextureSpread asks for one tap where the stage takes no box of them.
                const ShaderValue texel = sampleBox(m_Writer, m_Samplers[stage], scaled, m_Writer.member(m_Block, 8, stage));
                return m_Writer.select(m_Writer.equals(kind(stage), 0), m_Writer.constant({ 0.0f, 0.0f, 0.0f, 1.0f }), texel);
            }

            ShaderValue sample3D(std::uint32_t stage, ShaderValue coordinates)
            {
                switch (m_Variant.Dimensions[stage])
                {
                case TextureKind::Cube:
                    return m_Writer.sample(m_Samplers[stage], spv::Dim::Cube, coordinates);
                case TextureKind::Volume:
                    return m_Writer.sample(m_Samplers[stage], spv::Dim::Dim3D, coordinates);
                default:
                    return sample2D(stage, m_Writer.swizzle(coordinates, { 0, 1 }));
                }
            }

            ShaderValue signedBytes(ShaderValue unsignedValue, float low, float high, float divisor)
            {
                const ShaderValue bytes = m_Writer.multiply(unsignedValue, m_Writer.constant(255.0f));
                const ShaderValue upper = m_Writer.compare(spv::Op::OpFOrdGreaterThanEqual, bytes, m_Writer.constant(128.0f));
                const std::uint32_t n = bytes.Components;
                std::vector<ShaderValue> lanes;
                for (std::uint32_t lane = 0; lane < n; lane++)
                {
                    lanes.push_back(m_Writer.select(m_Writer.component(upper, lane), m_Writer.constant(high), m_Writer.constant(low)));
                }
                const ShaderValue offset = n == 1 ? lanes[0] : m_Writer.compose(lanes);
                return m_Writer.divide(m_Writer.subtract(bytes, offset), m_Writer.constant(divisor));
            }

            // FragmentTranslator::dotInput.
            ShaderValue dotInput(ShaderValue mapping, ShaderValue source)
            {
                const ShaderValue color = m_Writer.swizzle(texture(source), { 0, 1, 2 });
                ShaderValue result = color;
                result = m_Writer.select(m_Writer.equals(mapping, 1), signedBytes(color, 128.0f, 128.0f, 127.0f), result);
                result = m_Writer.select(m_Writer.equals(mapping, 2), signedBytes(color, -0.5f, 255.5f, 127.5f), result);
                result = m_Writer.select(m_Writer.equals(mapping, 3), signedBytes(color, 0.0f, 256.0f, 127.0f), result);
                return result;
            }

            ShaderValue inputStage(std::uint32_t stage)
            {
                switch (stage)
                {
                case 2:
                    return m_Writer.bits(m_OtherStageInput, 16, 2);
                case 3:
                    return m_Writer.bits(m_OtherStageInput, 20, 2);
                default:
                    return u(0);
                }
            }

            ShaderValue dotMapping(std::uint32_t stage)
            {
                return stage == 0 ? u(0) : m_Writer.bits(m_DotMapping, (stage - 1) * 4, 3);
            }

            ShaderValue dotProduct(std::uint32_t coordinates, std::uint32_t mappingStage)
            {
                return m_Writer.dot(m_Writer.swizzle(m_Coordinates[coordinates], { 0, 1, 2 }), dotInput(dotMapping(mappingStage), inputStage(mappingStage)));
            }

            ShaderValue earlierDot(std::uint32_t stage, std::uint32_t back)
            {
                return stage < back ? m_Writer.constant(0.0f) : m_Writer.load(m_Dot[stage - back], Float, 1);
            }

            // FragmentTranslator::fetch, a branch per mode.
            void fetch(std::uint32_t stage)
            {
                const ShaderValue coordinates = m_Coordinates[stage];
                const ShaderValue q = m_Writer.component(coordinates, 3);
                const ShaderValue stageMode = mode(stage);
                const ID result = m_Writer.variable(Float, 4, zero4());
                const auto when = [&](std::initializer_list<std::uint32_t> modes, auto&& body)
                {
                    ShaderValue condition = m_Writer.constantBool(false);
                    for (const std::uint32_t number : modes)
                    {
                        condition = m_Writer.logicalOr(condition, m_Writer.equals(stageMode, number));
                    }
                    m_Writer.ifThen(condition, body);
                };
                when({ 0x00 }, [&]
                {
                    m_Writer.store(result, m_Writer.constant({ 0.0f, 0.0f, 0.0f, 1.0f }));
                });
                when({ 0x01 }, [&]
                {
                    m_Writer.store(result, sample2D(stage, m_Writer.divide(m_Writer.swizzle(coordinates, { 0, 1 }), q)));
                });
                when({ 0x02 }, [&]
                {
                    m_Writer.store(result, sample3D(stage, m_Writer.divide(m_Writer.swizzle(coordinates, { 0, 1, 2 }), q)));
                });
                when({ 0x03 }, [&]
                {
                    m_Writer.store(result, sample3D(stage, m_Writer.swizzle(coordinates, { 0, 1, 2 })));
                });
                when({ 0x04 }, [&]
                {
                    m_Writer.store(result, m_Writer.clamp(coordinates, 0.0f, 1.0f));
                });
                when({ 0x05 }, [&]
                {
                    for (std::uint32_t lane = 0; lane < 4; lane++)
                    {
                        const ShaderValue value = m_Writer.component(coordinates, lane);
                        const ShaderValue atOrAbove = m_Writer.compare(spv::Op::OpFOrdGreaterThanEqual, value, m_Writer.constant(0.0f));
                        const ShaderValue below = m_Writer.compare(spv::Op::OpFOrdLessThan, value, m_Writer.constant(0.0f));
                        m_Writer.discardIf(m_Writer.select(m_Writer.bitSet(m_ClipPlaneMode, stage * 4 + lane), atOrAbove, below));
                    }
                });
                when({ 0x06, 0x07 }, [&]
                {
                    const ShaderValue source = texture(inputStage(stage));
                    const ShaderValue delta = m_Writer.swizzle(signedBytes(m_Writer.swizzle(source, { 2, 1, 0 }), 0.0f, 256.0f, 127.0f), { 0, 1 });
                    const ShaderValue matrix = m_Writer.member(m_Block, 6, stage);
                    const ShaderValue offset = m_Writer.compose({ m_Writer.dot(m_Writer.swizzle(matrix, { 0, 2 }), delta), m_Writer.dot(m_Writer.swizzle(matrix, { 1, 3 }), delta) });
                    const ShaderValue texel = sample2D(stage, m_Writer.add(m_Writer.swizzle(coordinates, { 0, 1 }), offset));
                    const ShaderValue luminance = m_Writer.member(m_Block, 7, stage);
                    const ShaderValue factor = m_Writer.add(m_Writer.multiply(m_Writer.component(luminance, 0), m_Writer.component(source, 0)), m_Writer.component(luminance, 1));
                    m_Writer.store(result, m_Writer.select(m_Writer.equals(stageMode, 0x07), m_Writer.multiply(texel, factor), texel));
                });
                when({ 0x09 }, [&]
                {
                    const ShaderValue dot = dotProduct(stage, stage);
                    m_Writer.store(m_Dot[stage], dot);
                    m_Writer.store(result, sample2D(stage, m_Writer.compose({ earlierDot(stage, 1), dot })));
                });
                when({ 0x0A, 0x11 }, [&]
                {
                    m_Writer.store(m_Dot[stage], dotProduct(stage, stage));
                });
                when({ 0x0B }, [&]
                {
                    // At stage 2: stage 3's product early, for the normal.
                    const ShaderValue dot = dotProduct(stage, stage);
                    m_Writer.store(m_Dot[stage], dot);
                    if (stage + 1 < TextureStages)
                    {
                        const ShaderValue next = dotProduct(stage + 1, stage + 1);
                        m_Writer.store(result, sample3D(stage, m_Writer.compose({ earlierDot(stage, 1), dot, next })));
                    }
                });
                when({ 0x0C }, [&]
                {
                    if (stage < 2)
                    {
                        return;
                    }
                    // At stage 3: the eye vector from the three stages' w.
                    const ShaderValue dot = dotProduct(stage, stage);
                    m_Writer.store(m_Dot[stage], dot);
                    const ShaderValue normal = m_Writer.compose({ earlierDot(stage, 2), earlierDot(stage, 1), dot });
                    const ShaderValue eye = m_Writer.compose({ m_Writer.component(m_Coordinates[stage - 2], 3), m_Writer.component(m_Coordinates[stage - 1], 3), m_Writer.component(m_Coordinates[stage], 3) });
                    const ShaderValue scaled = m_Writer.divide(m_Writer.multiply(m_Writer.multiply(normal, m_Writer.constant(2.0f)), m_Writer.dot(normal, eye)), m_Writer.dot(normal, normal));
                    m_Writer.store(result, sample3D(stage, m_Writer.subtract(scaled, eye)));
                });
                when({ 0x0D, 0x0E }, [&]
                {
                    const ShaderValue dot = dotProduct(stage, stage);
                    m_Writer.store(m_Dot[stage], dot);
                    m_Writer.store(result, sample3D(stage, m_Writer.compose({ earlierDot(stage, 2), earlierDot(stage, 1), dot })));
                });
                when({ 0x0F }, [&]
                {
                    m_Writer.store(result, sample2D(stage, m_Writer.swizzle(texture(inputStage(stage)), { 3, 0 })));
                });
                when({ 0x10 }, [&]
                {
                    m_Writer.store(result, sample2D(stage, m_Writer.swizzle(texture(inputStage(stage)), { 1, 2 })));
                });
                set(Texture0 + stage, load4(result));
            }

            // FragmentTranslator::input.
            ShaderValue input(ShaderValue byte, bool alphaPortion)
            {
                const ShaderValue whole = at(m_Registers, m_Writer.bits(byte, 0, 4));
                const ShaderValue alpha = m_Writer.bitSet(byte, 4);
                ShaderValue v;
                if (alphaPortion)
                {
                    v = m_Writer.select(alpha, m_Writer.component(whole, 3), m_Writer.component(whole, 2));
                }
                else
                {
                    v = m_Writer.select(alpha, m_Writer.splat(m_Writer.component(whole, 3), 3), m_Writer.swizzle(whole, { 0, 1, 2 }));
                }
                const ShaderValue mapping = m_Writer.integer(spv::Op::OpBitwiseAnd, byte, u(0xE0));
                const ShaderValue positive = m_Writer.maximum(v, m_Writer.constant(0.0f));
                ShaderValue result = m_Writer.negate(v);
                result = m_Writer.select(m_Writer.equals(mapping, 0xC0), v, result);
                result = m_Writer.select(m_Writer.equals(mapping, 0xA0), m_Writer.add(m_Writer.negate(positive), m_Writer.constant(0.5f)), result);
                result = m_Writer.select(m_Writer.equals(mapping, 0x80), m_Writer.subtract(positive, m_Writer.constant(0.5f)), result);
                result = m_Writer.select(m_Writer.equals(mapping, 0x60), m_Writer.add(m_Writer.multiply(positive, m_Writer.constant(-2.0f)), m_Writer.constant(1.0f)), result);
                result = m_Writer.select(m_Writer.equals(mapping, 0x40), m_Writer.subtract(m_Writer.multiply(positive, m_Writer.constant(2.0f)), m_Writer.constant(1.0f)), result);
                result = m_Writer.select(m_Writer.equals(mapping, 0x20), m_Writer.subtract(m_Writer.constant(1.0f), m_Writer.clamp(v, 0.0f, 1.0f)), result);
                result = m_Writer.select(m_Writer.equals(mapping, 0x00), positive, result);
                return result;
            }

            ShaderValue inputByte(ShaderValue inputs, std::uint32_t shift)
            {
                return m_Writer.bits(inputs, shift, 8);
            }

            // FragmentTranslator::mapOutput.
            ShaderValue mapOutput(ShaderValue v, ShaderValue mapping)
            {
                ShaderValue result = v;
                result = m_Writer.select(m_Writer.equals(mapping, 0x08), m_Writer.subtract(v, m_Writer.constant(0.5f)), result);
                result = m_Writer.select(m_Writer.equals(mapping, 0x10), m_Writer.multiply(v, m_Writer.constant(2.0f)), result);
                result = m_Writer.select(m_Writer.equals(mapping, 0x18), m_Writer.multiply(m_Writer.subtract(v, m_Writer.constant(0.5f)), m_Writer.constant(2.0f)), result);
                result = m_Writer.select(m_Writer.equals(mapping, 0x20), m_Writer.multiply(v, m_Writer.constant(4.0f)), result);
                result = m_Writer.select(m_Writer.equals(mapping, 0x30), m_Writer.divide(v, m_Writer.constant(2.0f)), result);
                return result;
            }

            struct Write
            {
                ShaderValue Register;
                ShaderValue Value;
                std::uint32_t Mask;
                // Whether the write happens, beyond its register being writable.
                ShaderValue Condition;
            };

            ShaderValue writable(ShaderValue number)
            {
                return any({ m_Writer.equals(number, Diffuse), m_Writer.equals(number, Specular), m_Writer.logicalAnd(m_Writer.compare(spv::Op::OpUGreaterThanEqual, number, u(Texture0)), lessEqual(number, 0xD)) });
            }

            // FragmentTranslator::portion.
            void portion(ShaderValue inputs, ShaderValue outputs, bool alpha, std::vector<Write>& writes)
            {
                const ShaderValue a = input(inputByte(inputs, 24), alpha);
                const ShaderValue b = input(inputByte(inputs, 16), alpha);
                const ShaderValue c = input(inputByte(inputs, 8), alpha);
                const ShaderValue d = input(inputByte(inputs, 0), alpha);
                const ShaderValue flags = m_Writer.integer(spv::Op::OpShiftRightLogical, outputs, u(12));
                const ShaderValue mapping = m_Writer.integer(spv::Op::OpBitwiseAnd, flags, u(0x38));
                const std::uint32_t components = alpha ? 1 : 3;
                const ShaderValue abRaw = m_Writer.select(m_Writer.bitSet(flags, 1), m_Writer.resize(m_Writer.dot(a, b), components), m_Writer.resize(m_Writer.multiply(a, b), components));
                const ShaderValue cdRaw = m_Writer.select(m_Writer.bitSet(flags, 0), m_Writer.resize(m_Writer.dot(c, d), components), m_Writer.resize(m_Writer.multiply(c, d), components));
                const ShaderValue ab = m_Writer.clamp(mapOutput(abRaw, mapping), -1.0f, 1.0f);
                const ShaderValue cd = m_Writer.clamp(mapOutput(cdRaw, mapping), -1.0f, 1.0f);
                const ShaderValue spareAlpha = m_Writer.component(reg(Spare0), 3);
                const ShaderValue halfway = m_Writer.compare(spv::Op::OpFOrdGreaterThanEqual, spareAlpha, m_Writer.constant(0.5f));
                const ShaderValue lowBit = m_Writer.equals(m_Writer.integer(spv::Op::OpBitwiseAnd, m_Writer.convertToInt(m_Writer.multiply(spareAlpha, m_Writer.constant(255.0f))), i(1)), 1);
                const ShaderValue condition = m_Writer.select(m_Writer.bitSet(m_CombinerControl, 8), halfway, lowBit);
                const ShaderValue sumRaw = m_Writer.select(m_Writer.bitSet(flags, 2), m_Writer.select(condition, cdRaw, abRaw), m_Writer.add(abRaw, cdRaw));
                const ShaderValue sum = m_Writer.clamp(mapOutput(sumRaw, mapping), -1.0f, 1.0f);
                const ShaderValue always = m_Writer.constantBool(true);
                const auto record = [&](ShaderValue number, ShaderValue value)
                {
                    if (alpha)
                    {
                        writes.push_back({ number, m_Writer.splat(value, 4), 0x1, always });
                    }
                    else
                    {
                        writes.push_back({ number, m_Writer.compose({ value, m_Writer.constant(0.0f) }), 0xE, always });
                    }
                };
                const ShaderValue abTarget = m_Writer.bits(outputs, 4, 4);
                const ShaderValue cdTarget = m_Writer.bits(outputs, 0, 4);
                record(abTarget, ab);
                if (!alpha)
                {
                    writes.push_back({ abTarget, m_Writer.splat(m_Writer.component(ab, 2), 4), 0x1, m_Writer.bitSet(flags, 7) });
                }
                record(cdTarget, cd);
                if (!alpha)
                {
                    writes.push_back({ cdTarget, m_Writer.splat(m_Writer.component(cd, 2), 4), 0x1, m_Writer.bitSet(flags, 6) });
                }
                record(m_Writer.bits(outputs, 8, 4), sum);
            }

            // FragmentTranslator::combinerStage, for a stage the loop counts.
            void combinerStage(ShaderValue stage)
            {
                const ShaderValue factor0 = m_Writer.select(m_Writer.bitSet(m_CombinerControl, 12), stage, u(0));
                const ShaderValue factor1 = m_Writer.select(m_Writer.bitSet(m_CombinerControl, 16), stage, u(0));
                set(Factor0, m_Writer.member(m_Block, 0, factor0));
                set(Factor1, m_Writer.member(m_Block, 1, factor1));
                const ShaderValue words = m_Writer.member(m_Block, 10, stage);
                std::vector<Write> writes;
                portion(m_Writer.component(words, 0), m_Writer.component(words, 1), false, writes);
                portion(m_Writer.component(words, 2), m_Writer.component(words, 3), true, writes);
                for (const Write& write : writes)
                {
                    m_Writer.ifThen(m_Writer.logicalAnd(write.Condition, writable(write.Register)), [&]
                    {
                        m_Writer.storeMasked(m_Writer.element(m_Registers, write.Register), write.Value, write.Mask);
                    });
                }
            }

            // FragmentTranslator::finalCombiner.
            ShaderValue finalCombiner()
            {
                set(Factor0, m_Writer.member(m_Block, 2, 0u));
                set(Factor1, m_Writer.member(m_Block, 2, 1u));
                const ShaderValue flags = m_Writer.bits(m_FinalInputs1, 0, 8);
                const ShaderValue specularRGB = m_Writer.swizzle(reg(Specular), { 0, 1, 2 });
                const ShaderValue spareRGB = m_Writer.swizzle(reg(Spare0), { 0, 1, 2 });
                const ShaderValue specular = m_Writer.select(m_Writer.bitSet(flags, 6), m_Writer.subtract(m_Writer.constant(1.0f), specularRGB), specularRGB);
                const ShaderValue spare = m_Writer.select(m_Writer.bitSet(flags, 5), m_Writer.subtract(m_Writer.constant(1.0f), spareRGB), spareRGB);
                const ShaderValue sumRaw = m_Writer.add(specular, spare);
                const ShaderValue sum = m_Writer.select(m_Writer.bitSet(flags, 7), m_Writer.clamp(sumRaw, 0.0f, 1.0f), sumRaw);
                set(Sum, m_Writer.compose({ sum, m_Writer.constant(0.0f) }));
                const ShaderValue e = input(inputByte(m_FinalInputs1, 24), false);
                const ShaderValue f = input(inputByte(m_FinalInputs1, 16), false);
                set(Product, m_Writer.compose({ m_Writer.multiply(e, f), m_Writer.constant(0.0f) }));
                const ShaderValue a = input(inputByte(m_FinalInputs0, 24), false);
                const ShaderValue b = input(inputByte(m_FinalInputs0, 16), false);
                const ShaderValue c = input(inputByte(m_FinalInputs0, 8), false);
                const ShaderValue d = input(inputByte(m_FinalInputs0, 0), false);
                const ShaderValue g = input(inputByte(m_FinalInputs1, 8), true);
                const ShaderValue rgb = m_Writer.add(d, m_Writer.mix(c, b, a));
                const ShaderValue combined = m_Writer.compose({ m_Writer.clamp(rgb, 0.0f, 1.0f), m_Writer.clamp(g, 0.0f, 1.0f) });
                // Without a final combiner, the result is r0, fogged.
                const ShaderValue fog = reg(Fog);
                const ShaderValue spare0 = reg(Spare0);
                const ShaderValue fogged = m_Writer.mix(m_Writer.swizzle(fog, { 0, 1, 2 }), m_Writer.clamp(m_Writer.swizzle(spare0, { 0, 1, 2 }), 0.0f, 1.0f), m_Writer.component(fog, 3));
                const ShaderValue plain = m_Writer.compose({ fogged, m_Writer.clamp(m_Writer.component(spare0, 3), 0.0f, 1.0f) });
                return m_Writer.select(m_Writer.logicalAnd(m_Writer.equals(m_FinalInputs0, 0), m_Writer.equals(m_FinalInputs1, 0)), plain, combined);
            }

            // FragmentTranslator::alphaTest.
            void alphaTest(ShaderValue alpha)
            {
                const ShaderValue value = m_Writer.extended(GLSLstd450Round, m_Writer.multiply(alpha, m_Writer.constant(255.0f)));
                const ShaderValue reference = m_Writer.component(m_Writer.member(m_Block, 4, 0u), 0);
                const ShaderValue function = m_Writer.bits(m_Flags, 9, 3);
                ShaderValue passes = m_Writer.constantBool(true);
                const auto test = [&](std::uint32_t number, spv::Op opcode)
                {
                    passes = m_Writer.select(m_Writer.equals(function, number), m_Writer.compare(opcode, value, reference), passes);
                };
                test(1, spv::Op::OpFOrdLessThan);
                test(2, spv::Op::OpFOrdEqual);
                test(3, spv::Op::OpFOrdLessThanEqual);
                test(4, spv::Op::OpFOrdGreaterThan);
                test(5, spv::Op::OpFOrdNotEqual);
                test(6, spv::Op::OpFOrdGreaterThanEqual);
                passes = m_Writer.select(m_Writer.equals(function, 0), m_Writer.constantBool(false), passes);
                m_Writer.discardIf(m_Writer.logicalNot(passes));
            }

            GeneralFragmentVariant m_Variant;
            ID m_Block = 0;
            ShaderValue m_CombinerControl;
            ShaderValue m_FinalInputs0;
            ShaderValue m_FinalInputs1;
            ShaderValue m_StageProgram;
            ShaderValue m_OtherStageInput;
            ShaderValue m_DotMapping;
            ShaderValue m_ClipPlaneMode;
            ShaderValue m_Flags;
            std::array<ID, TextureStages> m_Samplers{};
            std::array<ShaderValue, TextureStages> m_Coordinates{};
            std::array<ID, TextureStages> m_Dot{};
            ID m_Registers = 0;
        };
    }

    GeneralVertexVariant generalVariant(const VertexShaderKey& key) noexcept
    {
        return { .FlatShading = key.FlatShading };
    }

    GeneralFragmentVariant generalVariant(const FragmentShaderKey& key) noexcept
    {
        GeneralFragmentVariant variant{ .FlatShading = key.FlatShading };
        for (std::uint32_t stage = 0; stage < TextureStages; stage++)
        {
            const TextureKind kind = key.Textures[stage];
            variant.Dimensions[stage] = kind == TextureKind::Cube || kind == TextureKind::Volume ? kind : TextureKind::Normalized2D;
        }
        return variant;
    }

    std::uint32_t variantIndex(const GeneralFragmentVariant& variant) noexcept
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

    void fillGeneralData(const VertexShaderKey& key, GeneralVertexData& data) noexcept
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

    void fillGeneralData(const FragmentShaderKey& key, GeneralFragmentData& data) noexcept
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

    std::vector<std::uint32_t> writeGeneralVertexShader(const GeneralVertexVariant& variant)
    {
        return GeneralVertexWriter(variant).write();
    }

    std::vector<std::uint32_t> writeGeneralFragmentShader(const GeneralFragmentVariant& variant)
    {
        return GeneralFragmentWriter(variant).write();
    }
}
