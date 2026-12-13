#include "InputControl.hpp"

#include <runner/platform/Gamepads.hpp>
#include <runner/platform/Window.hpp>
#include <runner/xinput/XInput.hpp>

#include <new>
#include <string>

namespace runner
{
    InputControl::InputControl(platform::Window* hostWindow, platform::Gamepads* hostGamepads, xinput::XInput& xinput) noexcept :
        window(hostWindow),
        gamepads(hostGamepads),
        xInput(xinput)
    {
    }

    InputControl::~InputControl()
    {
        // The filter is a module's, which may go first.
        xInput.SetFilter(nullptr);
        SetMouseCaptured(false);
        SetTextInput(false);
        SetMotionSensors(false);
    }

    bool InputControl::IsFocused() const noexcept
    {
        return window && window->IsFocused();
    }

    bool InputControl::IsKeyHeld(KeyPosition position) const noexcept
    {
        return window && window->IsKeyHeld(position);
    }

    char32_t InputControl::KeyCharacter(KeyPosition position) const noexcept
    {
        return window ? window->KeyCharacter(position) : 0;
    }

    std::uint32_t InputControl::GetMouseButtons() const noexcept
    {
        return window ? window->GetMouseButtons() : 0;
    }

    MouseMotion InputControl::TakeMouseMotion() noexcept
    {
        if (!window)
        {
            return {};
        }
        const platform::PointerMotion motion = window->TakeMotion();
        return { motion.X, motion.Y, motion.Wheel };
    }

    void InputControl::SetMouseCaptured(bool captured) noexcept
    {
        if (window)
        {
            window->SetMouseCaptured(captured);
        }
    }

    void InputControl::SetControllerFilter(ControllerFilter* filter) noexcept
    {
        xInput.SetFilter(filter);
    }

    std::optional<std::array<float, 2>> InputControl::GetPointer() const noexcept
    {
        const auto place = window ? window->GetPointer() : std::nullopt;
        if (!place)
        {
            return std::nullopt;
        }
        return std::array{ place->X, place->Y };
    }

    void InputControl::SetCursorShown(bool shown) noexcept
    {
        if (window)
        {
            window->SetCursorShown(shown);
        }
    }

    bool InputControl::SetCursorImage(std::string_view path, float height) noexcept
    {
        try
        {
            return window && window->SetCursorImage(path, height);
        }
        catch (const std::bad_alloc&)
        {
            return false;
        }
    }

    void InputControl::SetTextInput(bool on) noexcept
    {
        if (window)
        {
            window->SetTextInput(on);
        }
    }

    std::optional<char32_t> InputControl::TakeText() noexcept
    {
        return window ? window->TakeText() : std::nullopt;
    }

    ControllerInfo InputControl::Controller(std::uint32_t port) const noexcept
    {
        return gamepads ? gamepads->Info(port) : ControllerInfo{};
    }

    void InputControl::SetMotionSensors(bool on) noexcept
    {
        if (gamepads)
        {
            gamepads->SetMotionSensors(on);
        }
    }

    std::size_t InputControl::TakeControllerEvents(std::span<ControllerEvent> events) noexcept
    {
        return gamepads ? gamepads->TakeEvents(events) : 0;
    }

    std::int64_t InputControl::ControllerProperty(std::uint32_t device, std::string_view key) const noexcept
    {
        try
        {
            return gamepads ? gamepads->Property(device, std::string(key).c_str()) : 0;
        }
        catch (const std::bad_alloc&)
        {
            return 0;
        }
    }

    bool InputControl::SendControllerEffect(std::uint32_t device, std::span<const std::uint8_t> report) noexcept
    {
        return gamepads && gamepads->SendEffect(device, report);
    }
}
