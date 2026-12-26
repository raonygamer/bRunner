#include <runner/platform/Gamepads.hpp>

#include "platform/SDLSession.hpp"
#include <runner/Log.hpp>
#ifdef __ANDROID__
#include "platform/android/BluetoothTriggers.hpp"
#include "platform/android/Waydroid.hpp"
#endif

#include <SDL3/SDL.h>

#include <algorithm>

namespace runner::platform
{
    namespace
    {
        /// Maximum duration requested from SDL for a single rumble, in milliseconds.
        constexpr std::uint32_t RumbleMilliseconds = 60'000;
        /// Time before polling should renew a held rumble to avoid SDL's timeout.
        constexpr std::chrono::milliseconds RumbleRenewal{ 30'000 };

        /// Mapping from SDL button positions to the bits returned in GamepadState.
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

        /// Reverses SDL's downward-positive vertical stick axis.
        ///
        /// @param value Raw vertical stick reading.
        /// @return Upward-positive reading, saturating the negation of -32768 at 32767.
        std::int16_t Upwards(std::int16_t value)
        {
            return static_cast<std::int16_t>(std::clamp(-static_cast<std::int32_t>(value), -32768, 32767));
        }

        /// Clamps negative trigger readings to the released position.
        ///
        /// @param value Raw trigger axis reading.
        /// @return Unsigned pressure from 0 to 32767.
        std::uint16_t Trigger(std::int16_t value)
        {
            return static_cast<std::uint16_t>(std::max<std::int16_t>(value, 0));
        }

        /// Selects the controller layout used for labels and device-specific features.
        ///
        /// @param type Controller type reported by SDL.
        /// @return Matching family, or Generic for unrecognized device types.
        ControllerFamily Family(SDL_GamepadType type)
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

        /// Recognizes controls that have a separate extra-button event.
        ///
        /// @param button Button index from an SDL event.
        /// @return Extra control code, or no value for other buttons.
        std::optional<ControllerEvent::Extra> Extra(std::uint8_t button)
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

        /// Absolute axis reading that must be exceeded to report motion past halfway.
        constexpr std::int32_t AxisPushed = 16384;
    }

    std::unique_ptr<Gamepads> Gamepads::Open()
    {
#ifdef __ANDROID__
        // Android's input events have no output reports. Enable SDL's USB
        // permission and HID path only for PS5 pads. Waydroid uses evdev.
        if (!waydroid::IsActive())
        {
            SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS5, "1");
            SDL_SetHint(SDL_HINT_JOYSTICK_ENHANCED_REPORTS, "1");
        }
#endif
        if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD))
        {
            LogLine("platform: game controllers unavailable: {}", SDL_GetError());
            return nullptr;
        }
        std::unique_ptr<Gamepads> gamepads(new Gamepads());
        gamepads->watching = SDL_AddEventWatch(Watch, gamepads.get());
        if (!gamepads->watching)
        {
            LogLine("platform: controller event watch failed: {}", SDL_GetError());
        }
        return gamepads;
    }

    Gamepads::~Gamepads()
    {
        if (watching)
        {
            SDL_RemoveEventWatch(Watch, this);
        }
        for (Port& port : ports)
        {
            Close(port);
        }
        QuitSubsystem(SDL_INIT_GAMEPAD);
    }

    void Gamepads::Close(Port& port)
    {
        if (port.Gamepad)
        {
            SDL_CloseGamepad(port.Gamepad);
        }
        port = {};
    }

    std::uint32_t Gamepads::Refresh()
    {
        std::scoped_lock lock(mutex);
        for (std::uint32_t i = 0; i < PortCount; i++)
        {
            Port& port = ports[i];
            if (port.Gamepad && !SDL_GamepadConnected(port.Gamepad))
            {
                LogLine("platform: port {} disconnected", i + 1);
                Close(port);
            }
        }
        int count = 0;
        SDL_JoystickID* ids = SDL_GetGamepads(&count);
        for (int i = 0; ids && i < count; i++)
        {
            const SDL_JoystickID id = ids[i];
            const bool known = std::ranges::any_of(ports, [&](const Port& port)
            {
                return port.Gamepad && port.ID == id;
            });
            const auto free = std::ranges::find_if(ports, [](const Port& port)
            {
                return port.Gamepad == nullptr;
            });
            if (known || free == ports.end())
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
            free->Info = { .Device = id, .Family = Family(SDL_GetGamepadType(gamepad)), .Touchpads = static_cast<std::uint32_t>(std::max(SDL_GetNumGamepadTouchpads(gamepad), 0)) };
            ApplySensors(*free);
            const char* name = SDL_GetGamepadName(gamepad);
            LogLine("platform: port {1} connected: {0}", name ? name : "unnamed controller", free - ports.begin() + 1);
        }
        SDL_free(ids);
        std::uint32_t connected = 0;
        for (std::uint32_t i = 0; i < PortCount; i++)
        {
            connected |= ports[i].Gamepad ? 1u << i : 0u;
        }
        return connected;
    }

    std::optional<GamepadState> Gamepads::State(std::uint32_t port)
    {
        std::scoped_lock lock(mutex);
        if (port >= PortCount || !ports[port].Gamepad)
        {
            return std::nullopt;
        }
        Port& entry = ports[port];
        SDL_Gamepad* gamepad = entry.Gamepad;
        GamepadState state;
        for (const auto& [button, bit] : Buttons)
        {
            state.Buttons |= SDL_GetGamepadButton(gamepad, button) ? static_cast<std::uint32_t>(bit) : 0u;
        }
        state.LeftX = SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFTX);
        state.LeftY = Upwards(SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFTY));
        state.RightX = SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_RIGHTX);
        state.RightY = Upwards(SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_RIGHTY));
        state.LeftTrigger = Trigger(SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER));
        state.RightTrigger = Trigger(SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER));
        // Titles read their controllers every frame, which keeps a held rumble going.
        if ((entry.RumbleLow || entry.RumbleHigh) && std::chrono::steady_clock::now() - entry.RumbleIssued >= RumbleRenewal)
        {
            RenewRumble(entry);
        }
        return state;
    }

    void Gamepads::SetRumble(std::uint32_t port, std::uint16_t low, std::uint16_t high)
    {
        std::scoped_lock lock(mutex);
        if (port >= PortCount || !ports[port].Gamepad)
        {
            return;
        }
        Port& entry = ports[port];
        if (entry.RumbleLow == low && entry.RumbleHigh == high)
        {
            return;
        }
        entry.RumbleLow = low;
        entry.RumbleHigh = high;
        RenewRumble(entry);
    }

    void Gamepads::RenewRumble(Port& port)
    {
        // Controllers without motors refuse, which changes nothing.
        static_cast<void>(SDL_RumbleGamepad(port.Gamepad, port.RumbleLow, port.RumbleHigh, port.RumbleLow || port.RumbleHigh ? RumbleMilliseconds : 0));
        port.RumbleIssued = std::chrono::steady_clock::now();
    }

    ControllerInfo Gamepads::Info(std::uint32_t port)
    {
        std::scoped_lock lock(mutex);
        return port < PortCount ? ports[port].Info : ControllerInfo{};
    }

    void Gamepads::SetMotionSensors(bool on)
    {
        std::scoped_lock lock(mutex);
        if (motionSensors == on)
        {
            return;
        }
        motionSensors = on;
        for (Port& port : ports)
        {
            ApplySensors(port);
        }
    }

    void Gamepads::ApplySensors(Port& port)
    {
        if (!port.Gamepad)
        {
            return;
        }
        // Only the sensors enabled here are disabled here: another user of the controller
        // may have its own on.
        const auto apply = [&](SDL_SensorType type, bool& owned)
        {
            if (motionSensors && !owned && SDL_GamepadHasSensor(port.Gamepad, type) && !SDL_GamepadSensorEnabled(port.Gamepad, type))
            {
                owned = SDL_SetGamepadSensorEnabled(port.Gamepad, type, true);
            }
            else if (!motionSensors && owned)
            {
                static_cast<void>(SDL_SetGamepadSensorEnabled(port.Gamepad, type, false));
                owned = false;
            }
        };
        apply(SDL_SENSOR_GYRO, port.Gyroscope);
        apply(SDL_SENSOR_ACCEL, port.Accelerometer);
    }

    Gamepads::Port* Gamepads::Find(std::uint32_t device)
    {
        const auto port = std::ranges::find_if(ports, [&](const Port& entry)
        {
            return entry.Gamepad && entry.ID == device;
        });
        return port != ports.end() ? &*port : nullptr;
    }

    std::int64_t Gamepads::Property(std::uint32_t device, const char* key)
    {
        std::scoped_lock lock(mutex);
        const Port* port = device ? Find(device) : nullptr;
        return port ? SDL_GetNumberProperty(SDL_GetJoystickProperties(SDL_GetGamepadJoystick(port->Gamepad)), key, 0) : 0;
    }

    bool Gamepads::SendEffect(std::uint32_t device, std::span<const std::uint8_t> report)
    {
        std::scoped_lock lock(mutex);
        const Port* port = device ? Find(device) : nullptr;
        if (!port || report.empty() || report.size() > 0x7FFFFFFF)
            return false;
        if (SDL_SendGamepadEffect(port->Gamepad, report.data(), static_cast<int>(report.size())))
            return true;
#ifdef __ANDROID__
        return waydroid::IsActive() ? waydroid::SendEffect(port->Gamepad, report) : android::SendBluetoothEffect(port->Gamepad, report);
#else
        return false;
#endif
    }

    std::size_t Gamepads::TakeEvents(std::span<ControllerEvent> buffer)
    {
        std::scoped_lock lock(eventMutex);
        const std::size_t count = std::min(buffer.size(), eventCount);
        for (std::size_t i = 0; i < count; i++)
        {
            buffer[i] = events[(eventFirst + i) % EventCapacity];
        }
        eventFirst = (eventFirst + count) % EventCapacity;
        eventCount -= count;
        return count;
    }

    void Gamepads::Push(const ControllerEvent& event)
    {
        std::scoped_lock lock(eventMutex);
        if (eventCount == EventCapacity)
        {
            eventFirst = (eventFirst + 1) % EventCapacity;
            eventCount--;
        }
        events[(eventFirst + eventCount) % EventCapacity] = event;
        eventCount++;
    }

    bool Gamepads::Watch(void* gamepads, SDL_Event* event)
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
                self.Push({ .Type = button.down ? Kind::Touch : Kind::ReleaseTouch, .Device = button.which, .Value = -1 });
            }
            else if (button.down)
            {
                self.Push({ .Type = Kind::ButtonDown, .Device = button.which });
            }
            if (const auto key = Extra(button.button))
            {
                self.Push({ .Type = Kind::ExtraButton, .Device = button.which, .Value = *key, .Down = button.down });
            }
        }
        break;
        case SDL_EVENT_GAMEPAD_AXIS_MOTION:
            if (event->gaxis.value < -AxisPushed || event->gaxis.value > AxisPushed)
            {
                self.Push({ .Type = Kind::Axis, .Device = event->gaxis.which, .Value = event->gaxis.value });
            }
            break;
        case SDL_EVENT_GAMEPAD_TOUCHPAD_DOWN:
        case SDL_EVENT_GAMEPAD_TOUCHPAD_MOTION:
        case SDL_EVENT_GAMEPAD_TOUCHPAD_UP: {
            const auto& contact = event->gtouchpad;
            self.Push({
                .Type = event->type == SDL_EVENT_GAMEPAD_TOUCHPAD_UP ? Kind::ReleaseTouch : Kind::Touch,
                .Device = contact.which,
                .Value = contact.finger,
                .Down = event->type == SDL_EVENT_GAMEPAD_TOUCHPAD_DOWN,
                .Reading = { contact.x, contact.y, contact.pressure },
                .Nanoseconds = contact.timestamp,
            });
        }
        break;
        case SDL_EVENT_GAMEPAD_REMOVED:
            self.Push({ .Type = Kind::Removed, .Device = event->gdevice.which });
            break;
        case SDL_EVENT_GAMEPAD_SENSOR_UPDATE: {
            const SDL_GamepadSensorEvent& reading = event->gsensor;
            if (reading.sensor == SDL_SENSOR_GYRO || reading.sensor == SDL_SENSOR_ACCEL)
            {
                self.Push({ .Type = reading.sensor == SDL_SENSOR_GYRO ? Kind::AngularVelocity : Kind::Acceleration, .Device = reading.which, .Reading = { reading.data[0], reading.data[1], reading.data[2] }, .Nanoseconds = reading.sensor_timestamp ? reading.sensor_timestamp : reading.timestamp });
            }
        }
        break;
        default:
            break;
        }
        return true;
    }
}
