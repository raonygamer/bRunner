#pragma once

#include <runner/Export.hpp>

#include <spirv/unified1/GLSL.std.450.h>
#include <spirv/unified1/spirv.hpp11>

#include <cstdint>
#include <initializer_list>
#include <span>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace runner::shader
{
    /// Builds a SPIR-V module in one pass, with the sections in the order the specification
    /// lays them out whatever order they are added in.
    ///
    /// Types and constants are made once each: asking for the same one again returns the same
    /// ID. Structures are the exception, since their decorations tell otherwise equal ones
    /// apart. One function is open at a time, between BeginFunction() and EndFunction(); the
    /// instructions of Op(), OpVoid(), GLSL(), Block() and FunctionVariable() go into it.
    /// @note The memory model is always Logical GLSL450, and GLSL.std.450 is the only extended
    ///       instruction set it can import.
    /// @see ShaderWriter, which writes a shader's main function over this with typed values.
    class RUNNER_API SPIRVBuilder
    {
    public:
        /// A result ID of the module; 0 is never one, and stands for "none" where an ID is optional.
        using ID = std::uint32_t;

        /// SPIR-V 1.3: Vulkan 1.1 and later take it, and SPIRV-Cross turns it into GLSL.
        static constexpr std::uint32_t DefaultVersion = 0x00010300;

        /// Starts an empty module.
        /// @param spirvVersion The SPIR-V version word of the header, as 0x00MMmm00 for version MM.mm.
        explicit SPIRVBuilder(std::uint32_t spirvVersion = DefaultVersion);

        /// Takes a new ID, for forward references such as a branch to a block not begun yet.
        /// @return The ID, one above the last taken.
        ID Reserve() noexcept
        {
            return bound++;
        }

        /// Declares a capability the module uses; declaring one twice declares it once.
        /// @param capability The capability.
        void Capability(spv::Capability capability);
        /// The GLSL.std.450 instruction set, imported on first use.
        /// @return The ID of its OpExtInstImport.
        ID GLSLInstructions();
        /// Adds an entry point.
        /// @param model The stage it runs as.
        /// @param function The function from BeginFunction() that it calls.
        /// @param name The name it is looked up by, such as "main".
        /// @param interface The global Input and Output variables it uses.
        void EntryPoint(spv::ExecutionModel model, ID function, std::string_view name, std::span<const ID> interface);
        /// Declares an execution mode of an entry point.
        /// @param function The entry point's function.
        /// @param mode The mode.
        /// @param literals The mode's operands, if it takes any.
        void ExecutionMode(ID function, spv::ExecutionMode mode, std::initializer_list<std::uint32_t> literals = {});
        /// Names an ID for debuggers and for SPIRV-Cross's output.
        /// @param target The ID named.
        /// @param name Its name.
        void Name(ID target, std::string_view name);
        /// Decorates an ID.
        /// @param target The ID decorated.
        /// @param decoration The decoration.
        /// @param literals The decoration's operands, if it takes any.
        void Decorate(ID target, spv::Decoration decoration, std::initializer_list<std::uint32_t> literals = {});
        /// Decorates a member of a structure type.
        /// @param structure The structure type, from TypeStruct().
        /// @param member The member's index, from 0.
        /// @param decoration The decoration.
        /// @param literals The decoration's operands, if it takes any.
        void DecorateMember(ID structure, std::uint32_t member, spv::Decoration decoration, std::initializer_list<std::uint32_t> literals = {});

        /// The void type.
        /// @return Its ID.
        ID TypeVoid();
        /// The boolean type.
        /// @return Its ID.
        ID TypeBool();
        /// A floating-point type.
        /// @param width Its width in bits.
        /// @return Its ID.
        ID TypeFloat(std::uint32_t width = 32);
        /// An integer type.
        /// @param width Its width in bits.
        /// @param isSigned Whether it is signed.
        /// @return Its ID.
        ID TypeInt(std::uint32_t width = 32, bool isSigned = true);
        /// A vector type.
        /// @param component The scalar type of its components.
        /// @param count The number of components, 2 to 4.
        /// @return Its ID.
        ID TypeVector(ID component, std::uint32_t count);
        /// A matrix type.
        /// @param column The vector type of its columns.
        /// @param columns The number of columns, 2 to 4.
        /// @return Its ID.
        ID TypeMatrix(ID column, std::uint32_t columns);
        /// An array type.
        /// @param element The type of its elements.
        /// @param length A constant, as from ConstantUInt(), holding the number of elements.
        /// @return Its ID.
        ID TypeArray(ID element, ID length);
        /// A new structure type, distinct from every other even where the members are the same.
        /// @param members The types of its members, in order.
        /// @return Its ID.
        ID TypeStruct(std::span<const ID> members);
        /// A pointer type.
        /// @param storage The storage class of what it points to.
        /// @param type The type it points to.
        /// @return Its ID.
        ID TypePointer(spv::StorageClass storage, ID type);
        /// A function type.
        /// @param returnType The type the function returns.
        /// @param parameters The types of its parameters, in order.
        /// @return Its ID.
        ID TypeFunction(ID returnType, std::span<const ID> parameters = {});
        /// An image type, with the operands of OpTypeImage.
        /// @param sampledType The scalar type a read of it gives.
        /// @param dimension Its dimension.
        /// @param depth Whether it is a depth image.
        /// @param arrayed Whether it is an array of images.
        /// @param multisampled Whether it is multisampled.
        /// @param sampled 1 for an image used with a sampler, 2 for a storage image, 0 for not known until run time.
        /// @param format Its texel format, Unknown for a sampled image.
        /// @return Its ID.
        ID TypeImage(ID sampledType, spv::Dim dimension, bool depth, bool arrayed, bool multisampled, std::uint32_t sampled, spv::ImageFormat format);
        /// A combined image and sampler type.
        /// @param image The image type, from TypeImage().
        /// @return Its ID.
        ID TypeSampledImage(ID image);

        /// A boolean constant.
        /// @param value Its value.
        /// @return Its ID.
        ID ConstantBool(bool value);
        /// A 32-bit floating-point constant.
        /// @param value Its value.
        /// @return Its ID.
        ID ConstantFloat(float value);
        /// A 32-bit signed integer constant.
        /// @param value Its value.
        /// @return Its ID.
        ID ConstantInt(std::int32_t value);
        /// A 32-bit unsigned integer constant.
        /// @param value Its value.
        /// @return Its ID.
        ID ConstantUInt(std::uint32_t value);
        /// A vector, matrix, array or structure constant.
        /// @param type Its type.
        /// @param constituents The constants it is made of, in order.
        /// @return Its ID.
        ID ConstantComposite(ID type, std::span<const ID> constituents);

        /// Declares a variable outside any function, in storage other than Function.
        /// @param pointerType A pointer type, from TypePointer(), to the variable's type in @p storage.
        /// @param storage Its storage class; Function is refused by an assertion.
        /// @return The variable's ID.
        ID GlobalVariable(ID pointerType, spv::StorageClass storage);

        /// Begins a function, then its first block.
        /// @param returnType The type it returns.
        /// @param functionType Its type, from TypeFunction().
        /// @param control Its function control hints.
        /// @return The function's ID.
        /// @note No other function may be open; an assertion checks it.
        ID BeginFunction(ID returnType, ID functionType, spv::FunctionControlMask control = spv::FunctionControlMask::MaskNone);
        /// Declares a Function variable of the open function, placed at the start of its first
        /// block as SPIR-V requires, wherever it is asked for.
        /// @param pointerType A pointer type, from TypePointer(), to the variable's type in Function storage.
        /// @return The variable's ID.
        ID FunctionVariable(ID pointerType);
        /// Begins a block of the open function.
        /// @param label The block's label, reserved earlier with Reserve() for branches to it;
        ///        0 for a new one.
        /// @return The block's label.
        /// @note The block before it must already end with a branch, return or kill.
        ID Block(ID label = 0);
        /// Ends the open function and moves it into the module.
        /// @note Its last block must already end with a branch, return or kill.
        void EndFunction();

        /// Adds an instruction with a result to the open function.
        /// @param opcode The instruction.
        /// @param resultType Its result type.
        /// @param operands The operands after the result type and result ID.
        /// @return The result's ID.
        ID Op(spv::Op opcode, ID resultType, std::initializer_list<std::uint32_t> operands);
        /// Adds an instruction with a result to the open function.
        /// @param opcode The instruction.
        /// @param resultType Its result type.
        /// @param operands The operands after the result type and result ID.
        /// @return The result's ID.
        ID Op(spv::Op opcode, ID resultType, std::span<const std::uint32_t> operands);
        /// Adds an instruction without a result or result type to the open function.
        /// @param opcode The instruction.
        /// @param operands Its operands.
        void OpVoid(spv::Op opcode, std::initializer_list<std::uint32_t> operands = {});
        /// Adds a GLSL.std.450 instruction to the open function, importing the set on first use.
        /// @param resultType Its result type.
        /// @param instruction The instruction.
        /// @param operands Its operands.
        /// @return The result's ID.
        ID GLSL(ID resultType, GLSLstd450 instruction, std::initializer_list<ID> operands);

        /// Assembles the module: the header, then each section in the specification's order.
        /// @return The module's words, ready for a driver or SPIRV-Cross.
        /// @note No function may be open; an assertion checks it.
        std::vector<std::uint32_t> Finish() const;

    private:
        /// Hashes the keys of #unique, a word at a time with FNV-1a.
        struct RUNNER_API KeyHash
        {
            /// Hashes a key.
            /// @param key An opcode followed by its operands.
            /// @return The hash.
            std::size_t operator()(const std::vector<std::uint32_t>& key) const noexcept;
        };

        /// Returns a type or constant, adding it on first request; the key is its opcode and
        /// operands.
        /// @param opcode The instruction that declares it.
        /// @param operands Its operands without the result ID.
        /// @param hasType Whether the first operand is a result type, which the result ID follows.
        /// @return Its ID.
        ID Unique(spv::Op opcode, std::initializer_list<std::uint32_t> operands, bool hasType = false);
        /// Returns a type or constant, adding it on first request; the key is its opcode and
        /// operands.
        /// @param opcode The instruction that declares it.
        /// @param operands Its operands without the result ID.
        /// @param hasType Whether the first operand is a result type, which the result ID follows.
        /// @return Its ID.
        ID Unique(spv::Op opcode, std::span<const std::uint32_t> operands, bool hasType);

        std::uint32_t version;                                              ///< The SPIR-V version word of the header.
        ID bound = 1;                                                       ///< The next ID Reserve() gives, and so the header's bound.
        ID glsl = 0;                                                        ///< The GLSL.std.450 import, 0 until GLSLInstructions() first imports it.
        std::vector<spv::Capability> capabilityList;                        ///< The capabilities declared, each once.
        std::vector<std::uint32_t> imports;                                 ///< The OpExtInstImport instructions.
        std::vector<std::uint32_t> entryPoints;                             ///< The OpEntryPoint instructions.
        std::vector<std::uint32_t> executionModes;                          ///< The OpExecutionMode instructions.
        std::vector<std::uint32_t> debug;                                   ///< The OpName instructions.
        std::vector<std::uint32_t> annotations;                             ///< The OpDecorate and OpMemberDecorate instructions.
        std::vector<std::uint32_t> globals;                                 ///< The types, constants and global variables.
        std::vector<std::uint32_t> functions;                               ///< The functions EndFunction() has finished.
        std::unordered_map<std::vector<std::uint32_t>, ID, KeyHash> unique; ///< The types and constants made by Unique(), by opcode and operands.

        /// The open function's OpFunction and first label.
        std::vector<std::uint32_t> functionHead;
        /// The open function's Function variables, which go at the start of its first block.
        std::vector<std::uint32_t> functionVariables;
        /// The rest of the open function's instructions.
        std::vector<std::uint32_t> functionBody;
        bool inFunction = false; ///< Whether a function is open.
    };
}
