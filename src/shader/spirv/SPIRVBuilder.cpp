#include <runner/shader/spirv/SPIRVBuilder.hpp>

#include <algorithm>
#include <bit>
#include <cassert>
#include <cstring>

namespace runner::shader
{
    /// Instruction encoding and module header constants.
    namespace
    {
        /// The generator word of the header: 0, no registered generator.
        constexpr std::uint32_t Generator = 0;

        /// Appends an instruction to a section: its word count and opcode, then its operands.
        /// @param section The section's words.
        /// @param opcode The instruction.
        /// @param operands Its operands, result type and result ID included where it has them.
        void Emit(std::vector<std::uint32_t>& section, spv::Op opcode, std::span<const std::uint32_t> operands)
        {
            const auto words = static_cast<std::uint32_t>(operands.size() + 1);
            section.push_back(words << 16 | static_cast<std::uint32_t>(opcode));
            section.insert(section.end(), operands.begin(), operands.end());
        }

        /// Appends an instruction to a section: its word count and opcode, then its operands.
        /// @param section The section's words.
        /// @param opcode The instruction.
        /// @param operands Its operands, result type and result ID included where it has them.
        void Emit(std::vector<std::uint32_t>& section, spv::Op opcode, std::initializer_list<std::uint32_t> operands)
        {
            Emit(section, opcode, std::span<const std::uint32_t>(operands.begin(), operands.size()));
        }

        /// Appends a literal string operand: UTF-8, zero terminated, padded with zeros to whole words.
        /// @param words The operands it is appended to.
        /// @param text The string.
        void AppendString(std::vector<std::uint32_t>& words, std::string_view text)
        {
            const std::size_t count = text.size() / 4 + 1;
            const std::size_t first = words.size();
            words.resize(first + count, 0);
            std::memcpy(words.data() + first, text.data(), text.size());
        }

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

    std::size_t SPIRVBuilder::KeyHash::operator()(const std::vector<std::uint32_t>& key) const noexcept
    {
        std::size_t hash = 0xCBF29CE484222325ull;
        for (const std::uint32_t value : key)
        {
            hash = (hash ^ value) * 0x100000001B3ull;
        }
        return hash;
    }

    SPIRVBuilder::SPIRVBuilder(std::uint32_t spirvVersion) :
        version(spirvVersion)
    {
    }

    void SPIRVBuilder::Capability(spv::Capability capability)
    {
        if (std::ranges::find(capabilityList, capability) == capabilityList.end())
        {
            capabilityList.push_back(capability);
        }
    }

    SPIRVBuilder::ID SPIRVBuilder::GLSLInstructions()
    {
        if (!glsl)
        {
            glsl = Reserve();
            std::vector<std::uint32_t> operands{ glsl };
            AppendString(operands, "GLSL.std.450");
            Emit(imports, spv::Op::OpExtInstImport, operands);
        }
        return glsl;
    }

    void SPIRVBuilder::EntryPoint(spv::ExecutionModel model, ID function, std::string_view name, std::span<const ID> interface)
    {
        std::vector<std::uint32_t> operands{ Word(model), function };
        AppendString(operands, name);
        operands.insert(operands.end(), interface.begin(), interface.end());
        Emit(entryPoints, spv::Op::OpEntryPoint, operands);
    }

    void SPIRVBuilder::ExecutionMode(ID function, spv::ExecutionMode mode, std::initializer_list<std::uint32_t> literals)
    {
        std::vector<std::uint32_t> operands{ function, Word(mode) };
        operands.insert(operands.end(), literals);
        Emit(executionModes, spv::Op::OpExecutionMode, operands);
    }

    void SPIRVBuilder::Name(ID target, std::string_view name)
    {
        std::vector<std::uint32_t> operands{ target };
        AppendString(operands, name);
        Emit(debug, spv::Op::OpName, operands);
    }

    void SPIRVBuilder::Decorate(ID target, spv::Decoration decoration, std::initializer_list<std::uint32_t> literals)
    {
        std::vector<std::uint32_t> operands{ target, Word(decoration) };
        operands.insert(operands.end(), literals);
        Emit(annotations, spv::Op::OpDecorate, operands);
    }

    void SPIRVBuilder::DecorateMember(ID structure, std::uint32_t member, spv::Decoration decoration, std::initializer_list<std::uint32_t> literals)
    {
        std::vector<std::uint32_t> operands{ structure, member, Word(decoration) };
        operands.insert(operands.end(), literals);
        Emit(annotations, spv::Op::OpMemberDecorate, operands);
    }

    SPIRVBuilder::ID SPIRVBuilder::Unique(spv::Op opcode, std::initializer_list<std::uint32_t> operands, bool hasType)
    {
        return Unique(opcode, std::span<const std::uint32_t>(operands.begin(), operands.size()), hasType);
    }

    SPIRVBuilder::ID SPIRVBuilder::Unique(spv::Op opcode, std::span<const std::uint32_t> operands, bool hasType)
    {
        std::vector<std::uint32_t> key;
        key.reserve(operands.size() + 1);
        key.push_back(Word(opcode));
        key.insert(key.end(), operands.begin(), operands.end());
        if (const auto it = unique.find(key); it != unique.end())
        {
            return it->second;
        }
        const ID id = Reserve();
        // The result ID follows the result type where there is one.
        std::vector<std::uint32_t> instruction;
        instruction.reserve(operands.size() + 1);
        if (hasType)
        {
            instruction.push_back(operands[0]);
            instruction.push_back(id);
            instruction.insert(instruction.end(), operands.begin() + 1, operands.end());
        }
        else
        {
            instruction.push_back(id);
            instruction.insert(instruction.end(), operands.begin(), operands.end());
        }
        Emit(globals, opcode, instruction);
        unique.emplace(std::move(key), id);
        return id;
    }

    SPIRVBuilder::ID SPIRVBuilder::TypeVoid()
    {
        return Unique(spv::Op::OpTypeVoid, {});
    }

    SPIRVBuilder::ID SPIRVBuilder::TypeBool()
    {
        return Unique(spv::Op::OpTypeBool, {});
    }

    SPIRVBuilder::ID SPIRVBuilder::TypeFloat(std::uint32_t width)
    {
        return Unique(spv::Op::OpTypeFloat, { width });
    }

    SPIRVBuilder::ID SPIRVBuilder::TypeInt(std::uint32_t width, bool isSigned)
    {
        return Unique(spv::Op::OpTypeInt, { width, isSigned ? 1u : 0u });
    }

    SPIRVBuilder::ID SPIRVBuilder::TypeVector(ID component, std::uint32_t count)
    {
        return Unique(spv::Op::OpTypeVector, { component, count });
    }

    SPIRVBuilder::ID SPIRVBuilder::TypeMatrix(ID column, std::uint32_t columns)
    {
        return Unique(spv::Op::OpTypeMatrix, { column, columns });
    }

    SPIRVBuilder::ID SPIRVBuilder::TypeArray(ID element, ID length)
    {
        return Unique(spv::Op::OpTypeArray, { element, length });
    }

    SPIRVBuilder::ID SPIRVBuilder::TypeStruct(std::span<const ID> members)
    {
        const ID id = Reserve();
        std::vector<std::uint32_t> operands{ id };
        operands.insert(operands.end(), members.begin(), members.end());
        Emit(globals, spv::Op::OpTypeStruct, operands);
        return id;
    }

    SPIRVBuilder::ID SPIRVBuilder::TypePointer(spv::StorageClass storage, ID type)
    {
        return Unique(spv::Op::OpTypePointer, { Word(storage), type });
    }

    SPIRVBuilder::ID SPIRVBuilder::TypeFunction(ID returnType, std::span<const ID> parameters)
    {
        std::vector<std::uint32_t> operands{ returnType };
        operands.insert(operands.end(), parameters.begin(), parameters.end());
        return Unique(spv::Op::OpTypeFunction, operands, false);
    }

    SPIRVBuilder::ID SPIRVBuilder::TypeImage(ID sampledType, spv::Dim dimension, bool depth, bool arrayed, bool multisampled, std::uint32_t sampled, spv::ImageFormat format)
    {
        return Unique(spv::Op::OpTypeImage, { sampledType, Word(dimension), depth ? 1u : 0u, arrayed ? 1u : 0u, multisampled ? 1u : 0u, sampled, Word(format) });
    }

    SPIRVBuilder::ID SPIRVBuilder::TypeSampledImage(ID image)
    {
        return Unique(spv::Op::OpTypeSampledImage, { image });
    }

    SPIRVBuilder::ID SPIRVBuilder::ConstantBool(bool value)
    {
        return Unique(value ? spv::Op::OpConstantTrue : spv::Op::OpConstantFalse, { TypeBool() }, true);
    }

    SPIRVBuilder::ID SPIRVBuilder::ConstantFloat(float value)
    {
        return Unique(spv::Op::OpConstant, { TypeFloat(), std::bit_cast<std::uint32_t>(value) }, true);
    }

    SPIRVBuilder::ID SPIRVBuilder::ConstantInt(std::int32_t value)
    {
        return Unique(spv::Op::OpConstant, { TypeInt(32, true), static_cast<std::uint32_t>(value) }, true);
    }

    SPIRVBuilder::ID SPIRVBuilder::ConstantUInt(std::uint32_t value)
    {
        return Unique(spv::Op::OpConstant, { TypeInt(32, false), value }, true);
    }

    SPIRVBuilder::ID SPIRVBuilder::ConstantComposite(ID type, std::span<const ID> constituents)
    {
        std::vector<std::uint32_t> operands{ type };
        operands.insert(operands.end(), constituents.begin(), constituents.end());
        return Unique(spv::Op::OpConstantComposite, operands, true);
    }

    SPIRVBuilder::ID SPIRVBuilder::GlobalVariable(ID pointerType, spv::StorageClass storage)
    {
        assert(storage != spv::StorageClass::Function);
        const ID id = Reserve();
        Emit(globals, spv::Op::OpVariable, { pointerType, id, Word(storage) });
        return id;
    }

    SPIRVBuilder::ID SPIRVBuilder::BeginFunction(ID returnType, ID functionType, spv::FunctionControlMask control)
    {
        assert(!inFunction);
        inFunction = true;
        const ID id = Reserve();
        Emit(functionHead, spv::Op::OpFunction, { returnType, id, Word(control), functionType });
        Emit(functionHead, spv::Op::OpLabel, { Reserve() });
        return id;
    }

    SPIRVBuilder::ID SPIRVBuilder::FunctionVariable(ID pointerType)
    {
        assert(inFunction);
        const ID id = Reserve();
        Emit(functionVariables, spv::Op::OpVariable, { pointerType, id, Word(spv::StorageClass::Function) });
        return id;
    }

    SPIRVBuilder::ID SPIRVBuilder::Block(ID label)
    {
        assert(inFunction);
        const ID id = label ? label : Reserve();
        Emit(functionBody, spv::Op::OpLabel, { id });
        return id;
    }

    void SPIRVBuilder::EndFunction()
    {
        assert(inFunction);
        functions.insert(functions.end(), functionHead.begin(), functionHead.end());
        functions.insert(functions.end(), functionVariables.begin(), functionVariables.end());
        functions.insert(functions.end(), functionBody.begin(), functionBody.end());
        Emit(functions, spv::Op::OpFunctionEnd, {});
        functionHead.clear();
        functionVariables.clear();
        functionBody.clear();
        inFunction = false;
    }

    SPIRVBuilder::ID SPIRVBuilder::Op(spv::Op opcode, ID resultType, std::initializer_list<std::uint32_t> operands)
    {
        return Op(opcode, resultType, std::span<const std::uint32_t>(operands.begin(), operands.size()));
    }

    SPIRVBuilder::ID SPIRVBuilder::Op(spv::Op opcode, ID resultType, std::span<const std::uint32_t> operands)
    {
        assert(inFunction);
        const ID id = Reserve();
        const auto words = static_cast<std::uint32_t>(operands.size() + 3);
        functionBody.push_back(words << 16 | Word(opcode));
        functionBody.push_back(resultType);
        functionBody.push_back(id);
        functionBody.insert(functionBody.end(), operands.begin(), operands.end());
        return id;
    }

    void SPIRVBuilder::OpVoid(spv::Op opcode, std::initializer_list<std::uint32_t> operands)
    {
        assert(inFunction);
        Emit(functionBody, opcode, operands);
    }

    SPIRVBuilder::ID SPIRVBuilder::GLSL(ID resultType, GLSLstd450 instruction, std::initializer_list<ID> operands)
    {
        std::vector<std::uint32_t> words{ GLSLInstructions(), static_cast<std::uint32_t>(instruction) };
        words.insert(words.end(), operands);
        return Op(spv::Op::OpExtInst, resultType, words);
    }

    std::vector<std::uint32_t> SPIRVBuilder::Finish() const
    {
        assert(!inFunction);
        std::vector<std::uint32_t> module{ spv::MagicNumber, version, Generator, bound, 0 };
        for (const spv::Capability capability : capabilityList)
        {
            Emit(module, spv::Op::OpCapability, { Word(capability) });
        }
        module.insert(module.end(), imports.begin(), imports.end());
        Emit(module, spv::Op::OpMemoryModel, { Word(spv::AddressingModel::Logical), Word(spv::MemoryModel::GLSL450) });
        for (const auto* section : { &entryPoints, &executionModes, &debug, &annotations, &globals, &functions })
        {
            module.insert(module.end(), section->begin(), section->end());
        }
        return module;
    }
}
