#include <brunner/platform/Gamepads.hpp>

#include "Log.hpp"
#include "platform/SDLSession.hpp"

#include <SDL3/SDL.h>

#include <algorithm>

namespace brunner::platform
{
    namespace
    {
        // SDL ends a rumble after at most this long; a held one is asked for again before.
        constexpr std::uint32_t RumbleMilliseconds = 60'000;
        constexpr std::chrono::milliseconds RumbleRenewal{ 30'000 };

        constexpr std::pair<SDL_GamepadButton, GamepadButton> Buttons[] = {
            { SDL_GAMEPAD_BUTTON_SOUTH, GamepadButton::South },
            { SDL_GAMEPAD_BUTTON_EAST, GamepadButton::East },
            { SDL_GAMEPAD_BUTTON_WEST, GamepadButton::West },
            { SDL_GAMEPAD_BUTTON_NORTH, GamepadButton::North },
            { SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, GamepadButton::LeftShoulder },
            { SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, GamepadButton::RightShoulder },
            { SDL_GAMEPAD_BUTTON_BACK, GamepadButton::Back },
            { SDL_GAMEPAD_BUTTON_START, GamepadButton::Start },
            { SDL_GAMEPAD_BUTTON_LEFT_STICK, GamepadButton::LeftStick },
            { SDL_GAMEPAD_BUTTON_RIGHT_STICK, GamepadButton::RightStick },
            { SDL_GAMEPAD_BUTTON_DPAD_UP, GamepadButton::DpadUp },
            { SDL_GAMEPAD_BUTTON_DPAD_DOWN, GamepadButton::DpadDown },
            { SDL_GAMEPAD_BUTTON_DPAD_LEFT, GamepadButton::DpadLeft },
            { SDL_GAMEPAD_BUTTON_DPAD_RIGHT, GamepadButton::DpadRight },
        };

        // SDL's vertical axes grow downwards.
        std::int16_t upwards(std::int16_t value)
        {
            return static_cast<std::int16_t>(std::clamp(-static_cast<std::int32_t>(value), -32768, 32767));
        }

        std::uint16_t trigger(std::int16_t value)
        {
            return static_cast<std::uint16_t>(std::max<std::int16_t>(value, 0));
        }

        ControllerFamily family(SDL_GamepadType type)
        {
            switch (type)
            {
            case SDL_GAMEPAD_TYPE_PS5:
                return ControllerFamily::DualSense;
            case SDL_GAMEPAD_TYPE_PS3:
            case SDL_GAMEPAD_TYPE_PS4:
                return ControllerFamily::PlayStation;
            case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
            case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
            case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
            case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
                return ControllerFamily::Nintendo;
            case SDL_GAMEPAD_TYPE_XBOX360:
            case SDL_GAMEPAD_TYPE_XBOXONE:
                return ControllerFamily::Xbox;
            default:
                return ControllerFamily::Generic;
            }
        }

        std::optional<ControllerEvent::Extra> extra(std::uint8_t button)
        {
            switch (button)
            {
            case SDL_GAMEPAD_BUTTON_TOUCHPAD:
                return ControllerEvent::Touchpad;
            case SDL_GAMEPAD_BUTTON_MISC1:
                return ControllerEvent::Misc;
            case SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1:
                return ControllerEvent::RightPaddle1;
            case SDL_GAMEPAD_BUTTON_LEFT_PADDLE1:
                return ControllerEvent::LeftPaddle1;
            case SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2:
                return ControllerEvent::RightPaddle2;
            case SDL_GAMEPAD_BUTTON_LEFT_PADDLE2:
                return ControllerEvent::LeftPaddle2;
            default:
                return std::nullopt;
            }
        }

        // Past half way.
        constexpr std::int32_t AxisPushed = 16384;
    }

    std::unique_ptr<Gamepads> Gamepads::open()
    {
        if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD))
        {
            logLine("platform: no game controller support: {}", SDL_GetError());
            return nullptr;
        }
        std::unique_ptr<Gamepads> gamepads(new Gamepads());
        gamepads->m_Watching = SDL_AddEventWatch(watch, gamepads.get());
        if (!gamepads->m_Watching)
        {
            logLine("platform: the controllers' events are not watched: {}", SDL_GetError());
        }
        return gamepads;
    }

    Gamepads::~Gamepads()
    {
        if (m_Watching)
        {
            SDL_RemoveEventWatch(watch, this);
        }
        for (Port& port : m_Ports)
        {
            close(port);
        }
        quitSubsystem(SDL_INIT_GAMEPAD);
    }

    void Gamepads::close(Port& port)
    {
        if (port.Gamepad)
        {
            SDL_CloseGamepad(port.Gamepad);
        }
        port = {};
    }

    std::uint32_t Gamepads::refresh()
    {
        std::scoped_lock lock(m_Mutex);
        for (std::uint32_t i = 0; i < PortCount; i++)
        {
            Port& port = m_Ports[i];
            if (port.Gamepad && !SDL_GamepadConnected(port.Gamepad))
            {
                logLine("platform: the controller on port {} disconnected", i + 1);
                close(port);
            }
        }
        int count = 0;
        SDL_JoystickID* ids = SDL_GetGamepads(&count);
        for (int i = 0; ids && i < count; i++)
        {
            const SDL_JoystickID id = ids[i];
            const bool known = std::ranges::any_of(m_Ports, [&](const Port& port)
            {
                return port.Gamepad && port.ID == id;
            });
            const auto free = std::ranges::find_if(m_Ports, [](const Port& port)
            {
                return port.Gamepad == nullptr;
            });
            if (known || free == m_Ports.end())
            {
                continue;
            }
            SDL_Gamepad* gamepad = SDL_OpenGamepad(id);
            if (!gamepad)
            {
                continue;
            }
            free->Gamepad = gamepad;
            free->ID = id;
            free->Info = { .Device = id, .Family = family(SDL_GetGamepadType(gamepad)), .Touchpads = static_cast<std::uint32_t>(std::max(SDL_GetNumGamepadTouchpads(gamepad), 0)) };
            applySensors(*free);
            const char* name = SDL_GetGamepadName(gamepad);
            logLine("platform: {} on port {}", name ? name : "a controller", free - m_Ports.begin() + 1);
        }
        SDL_free(ids);
        std::uint32_t connected = 0;
        for (std::uint32_t i = 0; i < PortCount; i++)
        {
            connected |= m_Ports[i].Gamepad ? 1u << i : 0u;
        }
        return connected;
    }

    std::optional<GamepadState> Gamepads::state(std::uint32_t port)
    {
        std::scoped_lock lock(m_Mutex);
        if (port >= PortCount || !m_Ports[port].Gamepad)
        {
            return std::nullopt;
        }
        Port& entry = m_Ports[port];
        SDL_Gamepad* gamepad = entry.Gamepad;
        GamepadState state;
        for (const auto& [button, bit] : Buttons)
        {
            state.Buttons |= SDL_GetGamepadButton(gamepad, button) ? static_cast<std::uint32_t>(bit) : 0u;
        }
        state.LeftX = SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFTX);
        state.LeftY = upwards(SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFTY));
        state.RightX = SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_RIGHTX);
        state.RightY = upwards(SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_RIGHTY));
        state.LeftTrigger = trigger(SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER));
        state.RightTrigger = trigger(SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER));
        // Titles read their controllers every frame, which keeps a held rumble going.
        if ((entry.RumbleLow || entry.RumbleHigh) && std::chrono::steady_clock::now() - entry.RumbleIssued >= RumbleRenewal)
        {
            renewRumble(entry);
        }
        return state;
    }

    void Gamepads::setRumble(std::uint32_t port, std::uint16_t low, std::uint16_t high)
    {
        std::scoped_lock lock(m_Mutex);
        if (port >= PortCount || !m_Ports[port].Gamepad)
        {
            return;
        }
        Port& entry = m_Ports[port];
        if (entry.RumbleLow == low && entry.RumbleHigh == high)
        {
            return;
        }
        entry.RumbleLow = low;
        entry.RumbleHigh = high;
        renewRumble(entry);
    }

    void Gamepads::renewRumble(Port& port)
    {
        // Controllers without motors refuse, which changes nothing.
        static_cast<void>(SDL_RumbleGamepad(port.Gamepad, port.RumbleLow, port.RumbleHigh, port.RumbleLow || port.RumbleHigh ? RumbleMilliseconds : 0));
        port.RumbleIssued = std::chrono::steady_clock::now();
    }

    ControllerInfo Gamepads::info(std::uint32_t port)
    {
        std::scoped_lock lock(m_Mutex);
        return port < PortCount ? m_Ports[port].Info : ControllerInfo{};
    }

    void Gamepads::setMotionSensors(bool on)
    {
        std::scoped_lock lock(m_Mutex);
        if (m_MotionSensors == on)
        {
            return;
        }
        m_MotionSensors = on;
        for (Port& port : m_Ports)
        {
            applySensors(port);
        }
    }

    void Gamepads::applySensors(Port& port)
    {
        if (!port.Gamepad)
        {
            return;
        }
        // Only the sensors enabled here are disabled here: another user of the controller
        // may have its own on.
        const auto apply = [&](SDL_SensorType type, bool& owned)
        {
            if (m_MotionSensors && !owned && SDL_GamepadHasSensor(port.Gamepad, type) && !SDL_GamepadSensorEnabled(port.Gamepad, type))
            {
                owned = SDL_SetGamepadSensorEnabled(port.Gamepad, type, true);
            }
            else if (!m_MotionSensors && owned)
            {
                static_cast<void>(SDL_SetGamepadSensorEnabled(port.Gamepad, type, false));
                owned = false;
            }
        };
        apply(SDL_SENSOR_GYRO, port.Gyroscope);
        apply(SDL_SENSOR_ACCEL, port.Accelerometer);
    }

    Gamepads::Port* Gamepads::find(std::uint32_t device)
    {
        const auto port = std::ranges::find_if(m_Ports, [&](const Port& entry)
        {
            return entry.Gamepad && entry.ID == device;
        });
        return port != m_Ports.end() ? &*port : nullptr;
    }

    std::int64_t Gamepads::property(std::uint32_t device, const char* key)
    {
        std::scoped_lock lock(m_Mutex);
        const Port* port = device ? find(device) : nullptr;
        return port ? SDL_GetNumberProperty(SDL_GetJoystickProperties(SDL_GetGamepadJoystick(port->Gamepad)), key, 0) : 0;
    }

    bool Gamepads::sendEffect(std::uint32_t device, std::span<const std::uint8_t> report)
    {
        std::scoped_lock lock(m_Mutex);
        const Port* port = device ? find(device) : nullptr;
        return port && !report.empty() && report.size() <= 0x7FFFFFFF && SDL_SendGamepadEffect(port->Gamepad, report.data(), static_cast<int>(report.size()));
    }

    std::size_t Gamepads::takeEvents(std::span<ControllerEvent> events)
    {
        std::scoped_lock lock(m_EventMutex);
        const std::size_t count = std::min(events.size(), m_EventCount);
        for (std::size_t i = 0; i < count; i++)
        {
            events[i] = m_Events[(m_EventFirst + i) % EventCapacity];
        }
        m_EventFirst = (m_EventFirst + count) % EventCapacity;
        m_EventCount -= count;
        return count;
    }

    void Gamepads::push(const ControllerEvent& event)
    {
        std::scoped_lock lock(m_EventMutex);
        if (m_EventCount == EventCapacity)
        {
            m_EventFirst = (m_EventFirst + 1) % EventCapacity;
            m_EventCount--;
        }
        m_Events[(m_EventFirst + m_EventCount) % EventCapacity] = event;
        m_EventCount++;
    }

    bool Gamepads::watch(void* gamepads, SDL_Event* event)
    {
        auto& self = *static_cast<Gamepads*>(gamepads);
        using Kind = ControllerEvent::Kind;
        switch (event->type)
        {
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        case SDL_EVENT_GAMEPAD_BUTTON_UP: {
            const SDL_GamepadButtonEvent& button = event->gbutton;
            if (button.button == SDL_GAMEPAD_BUTTON_TOUCHPAD)
            {
                self.push({ .Type = button.down ? Kind::Touch : Kind::ReleaseTouch, .Device = button.which, .Value = -1 });
            }
            else if (button.down)
            {
                self.push({ .Type = Kind::ButtonDown, .Device = button.which });
            }
            if (const auto key = extra(button.button))
            {
                self.push({ .Type = Kind::ExtraButton, .Device = button.which, .Value = *key, .Down = button.down });
            }
        }
        break;
        case SDL_EVENT_GAMEPAD_AXIS_MOTION:
            if (event->gaxis.value < -AxisPushed || event->gaxis.value > AxisPushed)
            {
                self.push({ .Type = Kind::Axis, .Device = event->gaxis.which, .Value = event->gaxis.value });
            }
            break;
        case SDL_EVENT_GAMEPAD_TOUCHPAD_DOWN:
        case SDL_EVENT_GAMEPAD_TOUCHPAD_MOTION:
        case SDL_EVENT_GAMEPAD_TOUCHPAD_UP:
            self.push({ .Type = event->type == SDL_EVENT_GAMEPAD_TOUCHPAD_UP ? Kind::ReleaseTouch : Kind::Touch, .Device = event->gtouchpad.which, .Value = event->gtouchpad.finger });
            break;
        case SDL_EVENT_GAMEPAD_REMOVED:
            self.push({ .Type = Kind::Removed, .Device = event->gdevice.which });
            break;
        case SDL_EVENT_GAMEPAD_SENSOR_UPDATE: {
            const SDL_GamepadSensorEvent& reading = event->gsensor;
            if (reading.sensor == SDL_SENSOR_GYRO || reading.sensor == SDL_SENSOR_ACCEL)
            {
                self.push({ .Type = reading.sensor == SDL_SENSOR_GYRO ? Kind::AngularVelocity : Kind::Acceleration, .Device = reading.which, .Reading = { reading.data[0], reading.data[1], reading.data[2] }, .Nanoseconds = reading.sensor_timestamp ? reading.sensor_timestamp : reading.timestamp });
            }
        }
        break;
        default:
            break;
        }
        return true;
    }
}
