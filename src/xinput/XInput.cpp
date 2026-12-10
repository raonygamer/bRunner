#include <runner/xinput/XInput.hpp>

#include "Log.hpp"
#include <runner/xinput/Symbols.hpp>

#include <cstring>

namespace runner::xinput
{
    using bjit::Address;
    using bjit::CallFrame;
    using platform::GamepadButton;

    namespace
    {
        constexpr std::uint8_t Pressed = 0xFF;

        std::uint8_t analog(const platform::GamepadState& state, GamepadButton button)
        {
            return state.held(button) ? Pressed : 0;
        }

        // From 0 to 32767, to the controller's 0 to 255.
        std::uint8_t analog(std::uint16_t trigger)
        {
            return static_cast<std::uint8_t>(trigger * 255u / 32767u);
        }

        ControllerPad toPad(const platform::GamepadState& state)
        {
            constexpr std::pair<GamepadButton, std::uint16_t> digital[] = {
                { GamepadButton::DpadUp, ControllerPad::DpadUp },
                { GamepadButton::DpadDown, ControllerPad::DpadDown },
                { GamepadButton::DpadLeft, ControllerPad::DpadLeft },
                { GamepadButton::DpadRight, ControllerPad::DpadRight },
                { GamepadButton::Start, ControllerPad::Start },
                { GamepadButton::Back, ControllerPad::Back },
                { GamepadButton::LeftStick, ControllerPad::LeftThumb },
                { GamepadButton::RightStick, ControllerPad::RightThumb },
            };
            ControllerPad pad;
            for (const auto& [button, bit] : digital)
            {
                pad.Buttons |= state.held(button) ? bit : 0;
            }
            pad.Analog[ControllerPad::A] = analog(state, GamepadButton::South);
            pad.Analog[ControllerPad::B] = analog(state, GamepadButton::East);
            pad.Analog[ControllerPad::X] = analog(state, GamepadButton::West);
            pad.Analog[ControllerPad::Y] = analog(state, GamepadButton::North);
            pad.Analog[ControllerPad::Black] = analog(state, GamepadButton::RightShoulder);
            pad.Analog[ControllerPad::White] = analog(state, GamepadButton::LeftShoulder);
            pad.Analog[ControllerPad::LeftTrigger] = analog(state.LeftTrigger);
            pad.Analog[ControllerPad::RightTrigger] = analog(state.RightTrigger);
            pad.LeftX = state.LeftX;
            pad.LeftY = state.LeftY;
            pad.RightX = state.RightX;
            pad.RightY = state.RightY;
            return pad;
        }

        // XINPUT_GAMEPAD has the same buttons, in the same order.
        layout::Gamepad toTitle(const ControllerPad& pad)
        {
            return { .Buttons = pad.Buttons, .AnalogButtons = pad.Analog, .ThumbLX = pad.LeftX, .ThumbLY = pad.LeftY, .ThumbRX = pad.RightX, .ThumbRY = pad.RightY };
        }
    }

    void XInput::bind(Address address, std::uint32_t argumentCount, bjit::HostFunction function)
    {
        // They leave the x87 alone: bRunner's build checks its code for x87 instructions
        // (bjit_check_x87), and what they reach is the platform's game controllers, through SDL, which bRunner links and checks.
        m_Recompiler.bindFunction(address, std::move(function), bjit::CallingConvention::Stdcall, argumentCount, bjit::HostTraits{ .X87 = bjit::X87Use::Leaves });
        m_Bound.push_back(address);
    }

    XInput::XInput(bjit::Recompiler& recompiler, bkrnl::Kernel& kernel, platform::Gamepads* gamepads) :
        m_Recompiler(recompiler),
        m_Kernel(kernel),
        m_Gamepads(gamepads)
    {
        bind(symbols::XInitDevices, 2, [this](CallFrame&)
        {
            std::scoped_lock lock(m_Mutex);
            m_Initialized = true;
            bjit::store(layout::DeviceType::Gamepad, layout::DeviceType{});
        });
        bind(symbols::XGetDeviceChanges, 3, [this](CallFrame& frame)
        {
            const Address type = frame.argument(0);
            std::uint32_t insertions = 0;
            std::uint32_t removals = 0;
            if (type == layout::DeviceType::Gamepad)
            {
                std::scoped_lock lock(m_Mutex);
                if (m_Initialized)
                {
                    const std::uint32_t current = refreshGamepads();
                    auto table = bjit::load<layout::DeviceType>(type);
                    insertions = current & ~table.PreviousConnected;
                    removals = table.PreviousConnected & ~current;
                    table.PreviousConnected = current;
                    table.ChangeConnected = 0;
                    bjit::store(type, table);
                }
            }
            bjit::store(frame.argument(1), insertions);
            bjit::store(frame.argument(2), removals);
            frame.returns((insertions | removals) != 0);
        });
        bind(symbols::XInputOpen, 4, [this](CallFrame& frame)
        {
            const Address type = frame.argument(0);
            const std::uint32_t port = frame.argument(1);
            std::scoped_lock lock(m_Mutex);
            if (type != layout::DeviceType::Gamepad || port >= platform::Gamepads::PortCount || (refreshGamepads() & 1u << port) == 0)
            {
                frame.returns(0);
                return;
            }
            const Address handle = m_Kernel.allocatePool(4);
            if (handle)
            {
                m_Devices.emplace(handle, Device{ .Port = port });
            }
            frame.returns(handle);
        });
        bind(symbols::XInputClose, 1, [this](CallFrame& frame)
        {
            const Address handle = frame.argument(0);
            std::scoped_lock lock(m_Mutex);
            const auto it = m_Devices.find(handle);
            if (it == m_Devices.end())
            {
                return;
            }
            if (m_Gamepads)
            {
                m_Gamepads->setRumble(it->second.Port, 0, 0);
            }
            m_Devices.erase(it);
            m_Kernel.freePool(handle);
        });
        bind(symbols::XInputGetState, 2, [this](CallFrame& frame)
        {
            frame.returns(getState(frame.argument(0), frame.argument(1)));
        });
        bind(symbols::XInputSetState, 2, [this](CallFrame& frame)
        {
            frame.returns(setState(frame.argument(0), frame.argument(1)));
        });
    }

    XInput::~XInput()
    {
        m_Recompiler.requestStop();
        static_cast<void>(m_Recompiler.waitForStop());
        for (const Address address : m_Bound)
        {
            static_cast<void>(m_Recompiler.unbindFunction(address));
        }
        for (const auto& [handle, device] : m_Devices)
        {
            if (m_Gamepads)
            {
                m_Gamepads->setRumble(device.Port, 0, 0);
            }
            m_Kernel.freePool(handle);
        }
    }

    void XInput::setFilter(ControllerFilter* filter) noexcept
    {
        std::scoped_lock lock(m_Mutex);
        m_Filter = filter;
    }

    bool XInput::connected(std::uint32_t port, bool controller) const noexcept
    {
        return m_Filter ? m_Filter->connected(port, controller) : controller;
    }

    std::uint32_t XInput::refreshGamepads()
    {
        const std::uint32_t controllers = m_Gamepads ? m_Gamepads->refresh() : 0;
        std::uint32_t current = 0;
        for (std::uint32_t port = 0; port < platform::Gamepads::PortCount; port++)
        {
            current |= connected(port, (controllers & 1u << port) != 0) ? 1u << port : 0u;
        }
        bjit::store(layout::DeviceType::Gamepad + offsetof(layout::DeviceType, CurrentConnected), current);
        return current;
    }

    std::uint32_t XInput::getState(Address handle, Address state)
    {
        std::scoped_lock lock(m_Mutex);
        const auto it = m_Devices.find(handle);
        if (it == m_Devices.end())
        {
            return layout::DeviceNotConnected;
        }
        Device& device = it->second;
        const auto current = m_Gamepads ? m_Gamepads->state(device.Port) : std::nullopt;
        if (!connected(device.Port, current.has_value()))
        {
            return layout::DeviceNotConnected;
        }
        ControllerPad read = current ? toPad(*current) : ControllerPad{};
        if (m_Filter)
        {
            m_Filter->filter(device.Port, read);
        }
        const layout::Gamepad pad = toTitle(read);
        if (std::memcmp(&pad, &device.Last, sizeof(pad)) != 0)
        {
            device.Last = pad;
            device.PacketNumber++;
        }
        bjit::store(state + layout::State::PacketNumber, device.PacketNumber);
        bjit::store(state + layout::State::Pad, pad);
        return layout::Success;
    }

    std::uint32_t XInput::setState(Address handle, Address feedback)
    {
        Address event = 0;
        {
            std::scoped_lock lock(m_Mutex);
            const auto it = m_Devices.find(handle);
            if (it == m_Devices.end() || (refreshGamepads() & 1u << it->second.Port) == 0)
            {
                bjit::store(feedback + layout::Feedback::Status, layout::DeviceNotConnected);
                return layout::DeviceNotConnected;
            }
            // The left motor is the heavy, low frequency one.
            auto left = bjit::load<std::uint16_t>(feedback + layout::Feedback::LeftMotorSpeed);
            auto right = bjit::load<std::uint16_t>(feedback + layout::Feedback::RightMotorSpeed);
            if (m_Filter)
            {
                m_Filter->rumble(it->second.Port, left, right);
            }
            // A port the filter stands a controller on may have none of the host's to rumble.
            if (m_Gamepads)
            {
                m_Gamepads->setRumble(it->second.Port, left, right);
            }
            bjit::store(feedback + layout::Feedback::Status, layout::Success);
            event = bjit::load<Address>(feedback + layout::Feedback::Event);
        }
        if (event)
        {
            static_cast<void>(m_Kernel.setEvent(event));
        }
        return layout::IOPending;
    }
}
