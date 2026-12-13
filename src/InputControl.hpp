#pragma once

#include <runner/Input.hpp>

namespace runner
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
    // XInput replacement's. hostWindow and hostGamepads may be null, where there is no display or no
    // controller support. Made once they are, and destroyed before them.
    class InputControl final : public Input
    {
    public:
        InputControl(platform::Window* hostWindow, platform::Gamepads* hostGamepads, xinput::XInput& xinput) noexcept;
        ~InputControl();
        InputControl(const InputControl&) = delete;
        InputControl& operator=(const InputControl&) = delete;

        bool IsFocused() const noexcept override;
        bool IsKeyHeld(KeyPosition position) const noexcept override;
        char32_t KeyCharacter(KeyPosition position) const noexcept override;
        std::uint32_t GetMouseButtons() const noexcept override;
        MouseMotion TakeMouseMotion() noexcept override;
        void SetMouseCaptured(bool captured) noexcept override;
        std::optional<std::array<float, 2>> GetPointer() const noexcept override;
        void SetCursorShown(bool shown) noexcept override;
        bool SetCursorImage(std::string_view path, float height) noexcept override;
        void SetTextInput(bool on) noexcept override;
        std::optional<char32_t> TakeText() noexcept override;
        void SetControllerFilter(ControllerFilter* filter) noexcept override;
        ControllerInfo Controller(std::uint32_t port) const noexcept override;
        void SetMotionSensors(bool on) noexcept override;
        std::size_t TakeControllerEvents(std::span<ControllerEvent> events) noexcept override;
        std::int64_t ControllerProperty(std::uint32_t device, std::string_view key) const noexcept override;
        bool SendControllerEffect(std::uint32_t device, std::span<const std::uint8_t> report) noexcept override;

    private:
        platform::Window* window;
        platform::Gamepads* gamepads;
        xinput::XInput& xInput;
    };
}
