#pragma once

#include <runner/Export.hpp>

#include <runner/nv2a/KelvinMethods.hpp>

#include <array>
#include <cstdint>
#include <span>

namespace runner::nv2a
{
    /// State of the NV2A 3D class used to translate draws.
    ///
    /// Tracks raw method words, vertex instructions, inline attributes and the constant registers shared by
    /// vertex programs, fixed-function matrices and the viewport.
    class RUNNER_API Kelvin final
    {
    public:
        /// Four words making up a single vertex program instruction.
        using Instruction = std::array<std::uint32_t, 4>;
        /// Four floating-point components of a constant or inline attribute.
        using Vector = std::array<float, 4>;

        /// Draw effect the GPU must process immediately after storing a method.
        enum class Effect : std::uint8_t
        {
            None, ///< State updated without completing a vertex.
            /// Inline position completed, making the current attributes one immediate-mode vertex.
            Vertex
        };

        /// Initializes empty method and transform state with inline attributes set to (0, 0, 0, 1).
        Kelvin();

        /// Stores a method word and updates the affected transform or vertex state.
        ///
        /// @param method Byte offset masked to the aligned Kelvin method space.
        /// @param value Raw data word from the method packet.
        /// @return Vertex when a complete inline position should emit a vertex, otherwise None.
        Effect Store(std::uint32_t method, std::uint32_t value);

        /// Stores a consecutive run when its writes have no intermediate draw effects.
        ///
        /// @param method First byte address in method space.
        /// @param values The packet's words in increasing method order.
        /// @return True for a completed run. False leaves all state unchanged for scalar dispatch.
        bool StoreRange(std::uint32_t method, std::span<const std::uint32_t> values);

        /// Reads the raw method state.
        ///
        /// @param method Byte offset masked to the aligned Kelvin method space.
        /// @return Last stored word or zero before the first write.
        std::uint32_t Value(std::uint32_t method) const noexcept
        {
            return methods[(method & (kelvin::MethodSpace - 4)) / 4];
        }

        /// Interprets a method word as a floating-point bit pattern.
        ///
        /// @param method Byte offset in method space.
        /// @return Float with the bits most recently stored at the offset.
        float FloatValue(std::uint32_t method) const noexcept;

        /// Exposes the current instruction store.
        ///
        /// @return Borrowed slots updated by subsequent program loads.
        const std::array<Instruction, kelvin::ProgramSlots>& GetProgram() const noexcept
        {
            return program;
        }

        /// Exposes the vertex program and fixed-function constants.
        ///
        /// @return Borrowed register array reflecting subsequent writes.
        const std::array<Vector, kelvin::ConstantRegisters>& GetConstants() const noexcept
        {
            return constants;
        }

        /// Retrieves the current per-attribute values for inline and disabled vertex arrays.
        ///
        /// @return Borrowed vectors updated by subsequent attribute writes.
        const std::array<Vector, kelvin::Attributes>& GetInlineAttributes() const noexcept
        {
            return inlineAttributes;
        }

        /// Identifies changes that require refreshing the draw's vertex uniform copy.
        ///
        /// @return Generation advanced by changes to constant, inline attribute or fog parameter bits.
        std::uint64_t GetVertexUniformGeneration() const noexcept
        {
            return vertexUniformGeneration;
        }

    private:
        /// Updates a transform component only when its bits change, ignoring rows beyond the constant store.
        ///
        /// @param row Constant register index.
        /// @param component Component index from zero to three.
        /// @param value Raw floating-point bits.
        void StoreConstant(std::uint32_t row, std::uint32_t component, std::uint32_t value);
        /// Maps the stored method word of a row-major four by four matrix to its shared transform register.
        ///
        /// @param method Byte offset just written.
        /// @param base Byte offset of the matrix bank.
        /// @param firstRow Constant register for the first matrix row.
        /// @param rowsApart Register distance between the starts of successive matrices.
        void StoreMatrix(std::uint32_t method, std::uint32_t base, std::uint32_t firstRow, std::uint32_t rowsApart);
        /// Updates one attribute component, tracking changes to its bit pattern.
        /// @param attribute The inline attribute slot.
        /// @param component The component within the attribute.
        /// @param value Its decoded value.
        void SetAttribute(std::uint32_t attribute, std::uint32_t component, float value);
        /// Updates all components written by one packed method.
        /// @param attribute The inline attribute slot.
        /// @param value The decoded components.
        void SetAttribute(std::uint32_t attribute, const Vector& value);

        /// Last word stored at each aligned method offset.
        std::array<std::uint32_t, kelvin::MethodSpace / 4> methods{};
        std::array<Instruction, kelvin::ProgramSlots> program{}; ///< Uploaded vertex instructions by program slot.
        /// Transform constants shared with fixed-function state.
        std::array<Vector, kelvin::ConstantRegisters> constants{};
        std::array<Vector, kelvin::Attributes> inlineAttributes{}; ///< Current value of each inline attribute.
        std::uint32_t programLoad = 0;                             ///< Slot for the next vertex instruction, advanced on its fourth word.
        std::uint32_t constantLoad = 0;                            ///< Register for the next transform constant, advanced on its fourth component.
        std::uint64_t vertexUniformGeneration = 1;                 ///< Revision for draw-time reuse of vertex uniforms.
    };
}
