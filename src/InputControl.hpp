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

    /// BRunner's Input: the window's keyboard and mouse, the host's controllers and the XInput replacement's.
    /// hostWindow and hostGamepads may be null, where there is no display or no controller support. Made once
    /// they are, and destroyed before them.
    class InputControl final : public Input
    {
    public:
        /// Connects host input to the console ports.
        ///
        /// @param hostWindow Window supplying desktop events or null offscreen.
        /// @param hostGamepads Controller backend or null when unavailable.
        /// @param xinput Title-facing port state.
        InputControl(platform::Window* hostWindow, platform::Gamepads* hostGamepads, xinput::XInput& xinput) noexcept;
        /// Removes the module filter and releases mouse capture, text input and sensors.
        ~InputControl();
        /// Prevents copying the live service and its registrations.
        InputControl(const InputControl&) = delete;
        /// Prevents copying the live service and its registrations.
        InputControl& operator=(const InputControl&) = delete;

        /// @copydoc Input::IsFocused
        bool IsFocused() const noexcept override;
        /// @copydoc Input::IsKeyHeld
        bool IsKeyHeld(KeyPosition position) const noexcept override;
        /// @copydoc Input::KeyCharacter
        char32_t KeyCharacter(KeyPosition position) const noexcept override;
        /// @copydoc Input::GetMouseButtons
        std::uint32_t GetMouseButtons() const noexcept override;
        /// @copydoc Input::TakeMouseMotion
        MouseMotion TakeMouseMotion() noexcept override;
        /// @copydoc Input::SetMouseCaptured
        void SetMouseCaptured(bool captured) noexcept override;
        /// @copydoc Input::GetPointer
        std::optional<std::array<float, 2>> GetPointer() const noexcept override;
        /// @copydoc Input::SetCursorShown
        void SetCursorShown(bool shown) noexcept override;
        /// @copydoc Input::SetCursorImage
        bool SetCursorImage(std::string_view path, float height) noexcept override;
        /// @copydoc Input::SetTextInput
        void SetTextInput(bool on) noexcept override;
        /// @copydoc Input::TakeText
        std::optional<char32_t> TakeText() noexcept override;
        /// @copydoc Input::SetControllerFilter
        void SetControllerFilter(ControllerFilter* filter) noexcept override;
        /// @copydoc Input::Controller
        ControllerInfo Controller(std::uint32_t port) const noexcept override;
        /// @copydoc Input::SetMotionSensors
        void SetMotionSensors(bool on) noexcept override;
        /// @copydoc Input::TakeControllerEvents
        std::size_t TakeControllerEvents(std::span<ControllerEvent> events) noexcept override;
        /// @copydoc Input::ControllerProperty
        std::int64_t ControllerProperty(std::uint32_t device, std::string_view key) const noexcept override;
        /// @copydoc Input::SendControllerEffect
        bool SendControllerEffect(std::uint32_t device, std::span<const std::uint8_t> report) noexcept override;

    private:
        platform::Window* window;     ///< Source of keyboard and pointer events when a window exists.
        platform::Gamepads* gamepads; ///< Optional source of controller events and capabilities.
        xinput::XInput& xInput;       ///< Console ports on which the installed filter operates.
    };
}
