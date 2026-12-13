#pragma once

#include <runner/Export.hpp>

#include <runner/nv2a/KelvinMethods.hpp>

#include <array>
#include <cstdint>
#include <span>

namespace runner::nv2a
{
    // The state of the NV2A's 3D class as the title's methods leave it: the last value of
    // each method, the vertex program and the transform constants, which the
    // fixed-function matrices and viewport share, and each attribute's inline value. The
    // GPU translates draws from it.
    class RUNNER_API Kelvin final
    {
    public:
        using Instruction = std::array<std::uint32_t, 4>;
        using Vector = std::array<float, 4>;

        // What storing a method finished.
        enum class Effect : std::uint8_t
        {
            None,
            // The inline position was written whole: an immediate-mode vertex.
            Vertex
        };

        Kelvin();

        Effect Store(std::uint32_t method, std::uint32_t value);

        /// Stores a consecutive run when its writes have no intermediate draw effects.
        ///
        /// @param method First byte address in method space.
        /// @param values The packet's words in increasing method order.
        /// @return True for a completed run. False leaves all state unchanged for scalar dispatch.
        bool StoreRange(std::uint32_t method, std::span<const std::uint32_t> values);

        // The value last written to method.
        std::uint32_t Value(std::uint32_t method) const noexcept
        {
            return methods[(method & (kelvin::MethodSpace - 4)) / 4];
        }

        float FloatValue(std::uint32_t method) const noexcept;

        const std::array<Instruction, kelvin::ProgramSlots>& GetProgram() const noexcept
        {
            return program;
        }

        const std::array<Vector, kelvin::ConstantRegisters>& GetConstants() const noexcept
        {
            return constants;
        }

        const std::array<Vector, kelvin::Attributes>& GetInlineAttributes() const noexcept
        {
            return inlineAttributes;
        }

        // Increases when the constants, the inline attributes or the fog parameters change,
        // so that copies of them are made again only then.
        std::uint64_t GetVertexUniformGeneration() const noexcept
        {
            return vertexUniformGeneration;
        }

    private:
        void StoreConstant(std::uint32_t row, std::uint32_t component, std::uint32_t value);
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

        std::array<std::uint32_t, kelvin::MethodSpace / 4> methods{};
        std::array<Instruction, kelvin::ProgramSlots> program{};
        std::array<Vector, kelvin::ConstantRegisters> constants{};
        std::array<Vector, kelvin::Attributes> inlineAttributes{};
        std::uint32_t programLoad = 0;
        std::uint32_t constantLoad = 0;
        std::uint64_t vertexUniformGeneration = 1;
    };
}
