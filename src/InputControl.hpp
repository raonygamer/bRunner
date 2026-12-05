#pragma once

#include <brunner/Input.hpp>

namespace brunner
{
    namespace platform
    {
        class Gamepads;
        class Window;
    }

    namespace xinput
    {
        class XInput;
    }

    // bRunner's Input: the window's keyboard and mouse, the host's controllers and the
    // XInput replacement's. window and gamepads may be null, where there is no display or no
    // controller support. Made once they are, and destroyed before them.
    class InputControl final : public Input
    {
    public:
        InputControl(platform::Window* window, platform::Gamepads* gamepads, xinput::XInput& xinput) noexcept;
        ~InputControl();
        InputControl(const InputControl&) = delete;
        InputControl& operator=(const InputControl&) = delete;

        bool focused() const noexcept override;
        bool keyHeld(KeyPosition position) const noexcept override;
        char32_t keyCharacter(KeyPosition position) const noexcept override;
        std::uint32_t mouseButtons() const noexcept override;
        MouseMotion takeMouseMotion() noexcept override;
        void setMouseCaptured(bool captured) noexcept override;
        std::optional<std::array<float, 2>> pointer() const noexcept override;
        void setCursorShown(bool shown) noexcept override;
        bool setCursorImage(std::string_view path, float height) noexcept override;
        void setTextInput(bool on) noexcept override;
        std::optional<char32_t> takeText() noexcept override;
        void setControllerFilter(ControllerFilter* filter) noexcept override;
        ControllerInfo controller(std::uint32_t port) const noexcept override;
        void setMotionSensors(bool on) noexcept override;
        std::size_t takeControllerEvents(std::span<ControllerEvent> events) noexcept override;
        std::int64_t controllerProperty(std::uint32_t device, std::string_view key) const noexcept override;
        bool sendControllerEffect(std::uint32_t device, std::span<const std::uint8_t> report) noexcept override;

    private:
        platform::Window* m_Window;
        platform::Gamepads* m_Gamepads;
        xinput::XInput& m_XInput;
    };
}
