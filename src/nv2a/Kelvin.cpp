#include <runner/nv2a/Kelvin.hpp>

#include <bit>
#include <cstring>

namespace runner::nv2a
{
    namespace
    {
        /// Tests membership in a contiguous bank of methods.
        ///
        /// @param method Method byte offset.
        /// @param first First byte offset in the bank.
        /// @param words Number of 32-bit method slots.
        /// @return True within the half-open byte range.
        bool InRange(std::uint32_t method, std::uint32_t first, std::uint32_t words) noexcept
        {
            return method >= first && method < first + words * 4;
        }

        /// Decodes one packed vertex component.
        ///
        /// @param bits Word with the desired component in bits zero through fifteen.
        /// @return Signed low half-word converted to float without normalization.
        float SignedShort(std::uint32_t bits) noexcept
        {
            return static_cast<float>(static_cast<std::int16_t>(bits & 0xFFFF));
        }
    }

    Kelvin::Kelvin()
    {
        // Attributes without a value read as (0, 0, 0, 1).
        for (Vector& attribute : inlineAttributes)
        {
            attribute = { 0.0f, 0.0f, 0.0f, 1.0f };
        }
    }

    float Kelvin::FloatValue(std::uint32_t method) const noexcept
    {
        return std::bit_cast<float>(Value(method));
    }

    void Kelvin::StoreConstant(std::uint32_t row, std::uint32_t component, std::uint32_t value)
    {
        if (row < kelvin::ConstantRegisters && std::bit_cast<std::uint32_t>(constants[row][component]) != value)
        {
            constants[row][component] = std::bit_cast<float>(value);
            vertexUniformGeneration++;
        }
    }

    void Kelvin::StoreMatrix(std::uint32_t method, std::uint32_t base, std::uint32_t firstRow, std::uint32_t rowsApart)
    {
        // Matrices of 16 floats, each row a constant register.
        const std::uint32_t word = (method - base) / 4;
        const std::uint32_t matrix = word / 16;
        const std::uint32_t entry = word % 16;
        StoreConstant(firstRow + matrix * rowsApart + entry / 4, entry % 4, Value(method));
    }

    void Kelvin::SetAttribute(std::uint32_t attribute, std::uint32_t component, float value)
    {
        float& current = inlineAttributes[attribute][component];
        if (std::bit_cast<std::uint32_t>(current) != std::bit_cast<std::uint32_t>(value))
        {
            current = value;
            vertexUniformGeneration++;
        }
    }

    void Kelvin::SetAttribute(std::uint32_t attribute, const Vector& value)
    {
        Vector& current = inlineAttributes[attribute];
        if (std::memcmp(&current, &value, sizeof(value)) != 0)
        {
            current = value;
            vertexUniformGeneration++;
        }
    }

    bool Kelvin::StoreRange(std::uint32_t method, std::span<const std::uint32_t> values)
    {
        using namespace kelvin;
        if (values.empty())
        {
            return false;
        }
        const auto words = values.size();
        if (method == SetTransformConstant && words <= SetTransformConstantWords && words % 4 == 0)
        {
            const auto rows = static_cast<std::uint32_t>(words / 4);
            if (constantLoad > ConstantRegisters - rows)
            {
                return false;
            }
            static_assert(sizeof(Vector) == 4 * sizeof(std::uint32_t));
            auto* destination = &constants[constantLoad];
            if (std::memcmp(destination, values.data(), values.size_bytes()) != 0)
            {
                std::memcpy(destination, values.data(), values.size_bytes());
                ++vertexUniformGeneration;
            }
            constantLoad += rows;
        }
        else if (method == SetTransformProgram && words <= SetTransformProgramWords && words % 4 == 0)
        {
            const auto rows = static_cast<std::uint32_t>(words / 4);
            if (programLoad > ProgramSlots - rows)
            {
                return false;
            }
            static_assert(sizeof(Instruction) == 4 * sizeof(std::uint32_t));
            std::memcpy(&program[programLoad], values.data(), values.size_bytes());
            programLoad += rows;
        }
        // These consecutive banks only update method values. Packets reaching
        // another bank, a cursor or a draw must go through Store in order.
        else if (!((method == SetCombinerFactor0 && words <= 32) ||
                   (method == SetCombinerAlphaInput && words <= 8) ||
                   (method == SetCombinerColorOutput && words <= 9) ||
                   (method == SetVertexDataArrayFormat && words <= Attributes)))
        {
            return false;
        }
        std::memcpy(&methods[method / 4], values.data(), values.size_bytes());
        return true;
    }

    Kelvin::Effect Kelvin::Store(std::uint32_t method, std::uint32_t value)
    {
        method &= kelvin::MethodSpace - 4;
        const std::uint32_t previous = methods[method / 4];
        methods[method / 4] = value;
        using namespace kelvin;
        if (InRange(method, SetTransformProgram, SetTransformProgramWords))
        {
            const std::uint32_t word = (method - SetTransformProgram) / 4 % 4;
            if (programLoad < ProgramSlots)
            {
                program[programLoad][word] = value;
            }
            programLoad += word == 3;
        }
        else if (InRange(method, SetTransformConstant, SetTransformConstantWords))
        {
            const std::uint32_t word = (method - SetTransformConstant) / 4 % 4;
            StoreConstant(constantLoad, word, value);
            constantLoad += word == 3;
        }
        else if (method == SetTransformProgramLoad)
        {
            programLoad = value;
        }
        else if (method == SetTransformConstantLoad)
        {
            constantLoad = value;
        }
        else if (InRange(method, SetCompositeMatrix, 16))
        {
            StoreMatrix(method, SetCompositeMatrix, CompositeMatrixRow, 8);
        }
        else if (InRange(method, SetProjectionMatrix, 16))
        {
            StoreMatrix(method, SetProjectionMatrix, ProjectionMatrixRow, 8);
        }
        else if (InRange(method, SetModelViewMatrix, 64))
        {
            StoreMatrix(method, SetModelViewMatrix, ModelViewMatrixRow, 8);
        }
        else if (InRange(method, SetInverseModelViewMatrix, 64))
        {
            StoreMatrix(method, SetInverseModelViewMatrix, InverseModelViewMatrixRow, 8);
        }
        else if (InRange(method, SetTextureMatrix, 64))
        {
            StoreMatrix(method, SetTextureMatrix, TextureMatrixRow, 8);
        }
        else if (InRange(method, SetFogPlane, 4))
        {
            StoreConstant(FogPlaneRow, (method - SetFogPlane) / 4, value);
        }
        else if (InRange(method, SetViewportScale, 4))
        {
            StoreConstant(ViewportScaleRow, (method - SetViewportScale) / 4, value);
        }
        else if (InRange(method, SetViewportOffset, 4))
        {
            StoreConstant(ViewportOffsetRow, (method - SetViewportOffset) / 4, value);
        }
        else if (InRange(method, SetFogParams, 2) && previous != value)
        {
            vertexUniformGeneration++;
        }
        else if (InRange(method, SetVertexData2F, 32))
        {
            const std::uint32_t word = (method - SetVertexData2F) / 4;
            SetAttribute(word / 2, word % 2, std::bit_cast<float>(value));
            if (word % 2 == 1)
            {
                SetAttribute(word / 2, 2, 0.0f);
                SetAttribute(word / 2, 3, 1.0f);
                return word / 2 == PositionAttribute ? Effect::Vertex : Effect::None;
            }
        }
        else if (InRange(method, SetVertexData2S, 16))
        {
            const std::uint32_t attribute = (method - SetVertexData2S) / 4;
            SetAttribute(attribute, { SignedShort(value), SignedShort(value >> 16), 0.0f, 1.0f });
            return attribute == PositionAttribute ? Effect::Vertex : Effect::None;
        }
        else if (InRange(method, SetVertexData4UB, 16))
        {
            const std::uint32_t attribute = (method - SetVertexData4UB) / 4;
            Vector components;
            for (std::uint32_t i = 0; i < 4; i++)
            {
                components[i] = static_cast<float>(value >> (i * 8) & 0xFF) / 255.0f;
            }
            SetAttribute(attribute, components);
            return attribute == PositionAttribute ? Effect::Vertex : Effect::None;
        }
        else if (InRange(method, SetVertexData4S, 32))
        {
            const std::uint32_t word = (method - SetVertexData4S) / 4;
            SetAttribute(word / 2, word % 2 * 2, SignedShort(value));
            SetAttribute(word / 2, word % 2 * 2 + 1, SignedShort(value >> 16));
            return word % 2 == 1 && word / 2 == PositionAttribute ? Effect::Vertex : Effect::None;
        }
        else if (InRange(method, SetVertexData4F, 64))
        {
            const std::uint32_t word = (method - SetVertexData4F) / 4;
            SetAttribute(word / 4, word % 4, std::bit_cast<float>(value));
            return word % 4 == 3 && word / 4 == PositionAttribute ? Effect::Vertex : Effect::None;
        }
        else if (InRange(method, SetVertex3F, 3))
        {
            const std::uint32_t component = (method - SetVertex3F) / 4;
            SetAttribute(PositionAttribute, component, std::bit_cast<float>(value));
            if (component == 2)
            {
                SetAttribute(PositionAttribute, 3, 1.0f);
                return Effect::Vertex;
            }
        }
        else if (InRange(method, SetVertex4F, 4))
        {
            const std::uint32_t component = (method - SetVertex4F) / 4;
            SetAttribute(PositionAttribute, component, std::bit_cast<float>(value));
            return component == 3 ? Effect::Vertex : Effect::None;
        }
        else if (method == SetDiffuseColor4UB)
        {
            // Stored as D3DCOLOR: blue in the low byte.
            SetAttribute(DiffuseAttribute, {
                                               static_cast<float>(value >> 16 & 0xFF) / 255.0f,
                                               static_cast<float>(value >> 8 & 0xFF) / 255.0f,
                                               static_cast<float>(value & 0xFF) / 255.0f,
                                               static_cast<float>(value >> 24) / 255.0f,
                                           });
        }
        return Effect::None;
    }
}
