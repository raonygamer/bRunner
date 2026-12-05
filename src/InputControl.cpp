#include "InputControl.hpp"

#include <brunner/platform/Gamepads.hpp>
#include <brunner/platform/Window.hpp>
#include <brunner/xinput/XInput.hpp>

#include <new>
#include <string>

namespace brunner
{
    InputControl::InputControl(platform::Window* window, platform::Gamepads* gamepads, xinput::XInput& xinput) noexcept :
        m_Window(window),
        m_Gamepads(gamepads),
        m_XInput(xinput)
    {
    }

    InputControl::~InputControl()
    {
        // The filter is a module's, which may go first.
        m_XInput.setFilter(nullptr);
        setMouseCaptured(false);
        setTextInput(false);
        setMotionSensors(false);
    }

    bool InputControl::focused() const noexcept
    {
        return m_Window && m_Window->focused();
    }

    bool InputControl::keyHeld(KeyPosition position) const noexcept
    {
        return m_Window && m_Window->keyHeld(position);
    }

    char32_t InputControl::keyCharacter(KeyPosition position) const noexcept
    {
        return m_Window ? m_Window->keyCharacter(position) : 0;
    }

    std::uint32_t InputControl::mouseButtons() const noexcept
    {
        return m_Window ? m_Window->mouseButtons() : 0;
    }

    MouseMotion InputControl::takeMouseMotion() noexcept
    {
        if (!m_Window)
        {
            return {};
        }
        const platform::PointerMotion motion = m_Window->takeMotion();
        return { motion.X, motion.Y, motion.Wheel };
    }

    void InputControl::setMouseCaptured(bool captured) noexcept
    {
        if (m_Window)
        {
            m_Window->setMouseCaptured(captured);
        }
    }

    void InputControl::setControllerFilter(ControllerFilter* filter) noexcept
    {
        m_XInput.setFilter(filter);
    }

    std::optional<std::array<float, 2>> InputControl::pointer() const noexcept
    {
        const auto place = m_Window ? m_Window->pointer() : std::nullopt;
        if (!place)
        {
            return std::nullopt;
        }
        return std::array{ place->X, place->Y };
    }

    void InputControl::setCursorShown(bool shown) noexcept
    {
        if (m_Window)
        {
            m_Window->setCursorShown(shown);
        }
    }

    bool InputControl::setCursorImage(std::string_view path, float height) noexcept
    {
        try
        {
            return m_Window && m_Window->setCursorImage(path, height);
        }
        catch (const std::bad_alloc&)
        {
            return false;
        }
    }

    void InputControl::setTextInput(bool on) noexcept
    {
        if (m_Window)
        {
            m_Window->setTextInput(on);
        }
    }

    std::optional<char32_t> InputControl::takeText() noexcept
    {
        return m_Window ? m_Window->takeText() : std::nullopt;
    }

    ControllerInfo InputControl::controller(std::uint32_t port) const noexcept
    {
        return m_Gamepads ? m_Gamepads->info(port) : ControllerInfo{};
    }

    void InputControl::setMotionSensors(bool on) noexcept
    {
        if (m_Gamepads)
        {
            m_Gamepads->setMotionSensors(on);
        }
    }

    std::size_t InputControl::takeControllerEvents(std::span<ControllerEvent> events) noexcept
    {
        return m_Gamepads ? m_Gamepads->takeEvents(events) : 0;
    }

    std::int64_t InputControl::controllerProperty(std::uint32_t device, std::string_view key) const noexcept
    {
        try
        {
            return m_Gamepads ? m_Gamepads->property(device, std::string(key).c_str()) : 0;
        }
        catch (const std::bad_alloc&)
        {
            return 0;
        }
    }

    bool InputControl::sendControllerEffect(std::uint32_t device, std::span<const std::uint8_t> report) noexcept
    {
        return m_Gamepads && m_Gamepads->sendEffect(device, report);
    }
}
