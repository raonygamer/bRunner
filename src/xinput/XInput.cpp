#include <runner/xinput/XInput.hpp>

#include <runner/Log.hpp>
#include <runner/game/Bindings.hpp>
#include <runner/xinput/Symbols.hpp>

#include <cstring>

namespace runner::xinput
{
    using bjit::guest::Address;
    using bjit::guest::CallFrame;
    /// Host controls used for the physical-to-console mapping.
    using platform::GamepadButton;

    namespace
    {
        constexpr std::uint8_t Pressed = 0xFF; ///< Maximum pressure reported for a digital contact.

        /// Converts a digital host button into analogue pressure.
        ///
        /// @param state Current host report.
        /// @param button Contact to sample.
        /// @return Full pressure when held, zero otherwise.
        std::uint8_t Analog(const platform::GamepadState& state, GamepadButton button)
        {
            return state.Held(button) ? Pressed : 0;
        }

        /// Scales trigger travel to the console range.
        ///
        /// @param trigger Host sample from 0 to 32767.
        /// @return Pressure from 0 to 255.
        std::uint8_t Analog(std::uint16_t trigger)
        {
            return static_cast<std::uint8_t>(trigger * 255u / 32767u);
        }

        /// Maps physical positions to Xbox controls before module filtering.
        ///
        /// @param state Latest host sample.
        /// @return A console report with the shoulder buttons mapped to White and Black.
        ControllerPad ToPad(const platform::GamepadState& state)
        {
            constexpr std::pair<GamepadButton, std::uint16_t> Digital[] = {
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
            for (const auto& [button, bit] : Digital)
            {
                pad.Buttons |= state.Held(button) ? bit : 0;
            }
            pad.Analog[ControllerPad::A] = Analog(state, GamepadButton::South);
            pad.Analog[ControllerPad::B] = Analog(state, GamepadButton::East);
            pad.Analog[ControllerPad::X] = Analog(state, GamepadButton::West);
            pad.Analog[ControllerPad::Y] = Analog(state, GamepadButton::North);
            pad.Analog[ControllerPad::Black] = Analog(state, GamepadButton::RightShoulder);
            pad.Analog[ControllerPad::White] = Analog(state, GamepadButton::LeftShoulder);
            pad.Analog[ControllerPad::LeftTrigger] = Analog(state.LeftTrigger);
            pad.Analog[ControllerPad::RightTrigger] = Analog(state.RightTrigger);
            pad.LeftX = state.LeftX;
            pad.LeftY = state.LeftY;
            pad.RightX = state.RightX;
            pad.RightY = state.RightY;
            return pad;
        }

        /// Packs a filtered controller sample for guest memory.
        ///
        /// @param pad State presented to the title.
        /// @return The XDK report in console field order.
        layout::Gamepad ToTitle(const ControllerPad& pad)
        {
            return { .Buttons = pad.Buttons, .AnalogButtons = pad.Analog, .ThumbLX = pad.LeftX, .ThumbLY = pad.LeftY, .ThumbRX = pad.RightX, .ThumbRY = pad.RightY };
        }
    }

    void XInput::Bind(Address address, std::uint32_t argumentCount, bjit::guest::HostFunction function)
    {
        machine.BindFunction(address, std::move(function), bjit::guest::CallingConvention::Stdcall, argumentCount, game::LibraryTraits);
        bound.push_back(address);
    }

    XInput::XInput(bjit::guest::Machine& guestMachine, bkrnl::Kernel& guestKernel, platform::Gamepads* hostGamepads) :
        machine(guestMachine),
        kernel(guestKernel),
        gamepads(hostGamepads)
    {
        Bind(symbols::XInitDevices, 2, [this](CallFrame&)
        {
            std::scoped_lock lock(mutex);
            initialized = true;
            bjit::guest::Store(layout::DeviceType::Gamepad, layout::DeviceType{});
        });
        Bind(symbols::XGetDeviceChanges, 3, [this](CallFrame& frame)
        {
            const Address type = frame.GetArgument(0);
            std::uint32_t insertions = 0;
            std::uint32_t removals = 0;
            if (type == layout::DeviceType::Gamepad)
            {
                std::scoped_lock lock(mutex);
                if (initialized)
                {
                    const std::uint32_t current = RefreshGamepads();
                    auto table = bjit::guest::Load<layout::DeviceType>(type);
                    insertions = current & ~table.PreviousConnected;
                    removals = table.PreviousConnected & ~current;
                    table.PreviousConnected = current;
                    table.ChangeConnected = 0;
                    bjit::guest::Store(type, table);
                }
            }
            bjit::guest::Store(frame.GetArgument(1), insertions);
            bjit::guest::Store(frame.GetArgument(2), removals);
            frame.SetResult((insertions | removals) != 0);
        });
        Bind(symbols::XInputOpen, 4, [this](CallFrame& frame)
        {
            const Address type = frame.GetArgument(0);
            const std::uint32_t port = frame.GetArgument(1);
            std::scoped_lock lock(mutex);
            if (type != layout::DeviceType::Gamepad || port >= platform::Gamepads::PortCount || (RefreshGamepads() & 1u << port) == 0)
            {
                frame.SetResult(0);
                return;
            }
            const Address handle = kernel.AllocatePool(4);
            if (handle)
            {
                devices.emplace(handle, Device{ .Port = port });
            }
            frame.SetResult(handle);
        });
        Bind(symbols::XInputClose, 1, [this](CallFrame& frame)
        {
            const Address handle = frame.GetArgument(0);
            std::scoped_lock lock(mutex);
            const auto it = devices.find(handle);
            if (it == devices.end())
            {
                return;
            }
            if (gamepads)
            {
                gamepads->SetRumble(it->second.Port, 0, 0);
            }
            devices.erase(it);
            kernel.FreePool(handle);
        });
        Bind(symbols::XInputGetState, 2, [this](CallFrame& frame)
        {
            frame.SetResult(GetState(frame.GetArgument(0), frame.GetArgument(1)));
        });
        Bind(symbols::XInputSetState, 2, [this](CallFrame& frame)
        {
            frame.SetResult(SetState(frame.GetArgument(0), frame.GetArgument(1)));
        });
    }

    XInput::~XInput()
    {
        machine.RequestStop();
        static_cast<void>(machine.WaitForStop());
        for (const Address address : bound)
        {
            static_cast<void>(machine.UnbindFunction(address));
        }
        for (const auto& [handle, device] : devices)
        {
            if (gamepads)
            {
                gamepads->SetRumble(device.Port, 0, 0);
            }
            kernel.FreePool(handle);
        }
    }

    void XInput::SetFilter(ControllerFilter* controllerFilter) noexcept
    {
        std::scoped_lock lock(mutex);
        filter = controllerFilter;
    }

    bool XInput::IsConnected(std::uint32_t port, bool controller) const noexcept
    {
        return filter ? filter->IsConnected(port, controller) : controller;
    }

    std::uint32_t XInput::RefreshGamepads()
    {
        const std::uint32_t controllers = gamepads ? gamepads->Refresh() : 0;
        std::uint32_t current = 0;
        for (std::uint32_t port = 0; port < platform::Gamepads::PortCount; port++)
        {
            current |= IsConnected(port, (controllers & 1u << port) != 0) ? 1u << port : 0u;
        }
        bjit::guest::Store(layout::DeviceType::Gamepad + offsetof(layout::DeviceType, CurrentConnected), current);
        return current;
    }

    std::uint32_t XInput::GetState(Address handle, Address state)
    {
        std::scoped_lock lock(mutex);
        const auto it = devices.find(handle);
        if (it == devices.end())
        {
            return layout::DeviceNotConnected;
        }
        Device& device = it->second;
        const auto current = gamepads ? gamepads->State(device.Port) : std::nullopt;
        if (!IsConnected(device.Port, current.has_value()))
        {
            return layout::DeviceNotConnected;
        }
        ControllerPad read = current ? ToPad(*current) : ControllerPad{};
        if (filter)
        {
            filter->Filter(device.Port, read);
        }
        const layout::Gamepad pad = ToTitle(read);
        if (std::memcmp(&pad, &device.Last, sizeof(pad)) != 0)
        {
            device.Last = pad;
            device.PacketNumber++;
        }
        bjit::guest::Store(state + layout::State::PacketNumber, device.PacketNumber);
        bjit::guest::Store(state + layout::State::Pad, pad);
        return layout::Success;
    }

    std::uint32_t XInput::SetState(Address handle, Address feedback)
    {
        Address event = 0;
        {
            std::scoped_lock lock(mutex);
            const auto it = devices.find(handle);
            if (it == devices.end() || (RefreshGamepads() & 1u << it->second.Port) == 0)
            {
                bjit::guest::Store(feedback + layout::Feedback::Status, layout::DeviceNotConnected);
                return layout::DeviceNotConnected;
            }
            // The left motor is the heavy, low frequency one.
            auto left = bjit::guest::Load<std::uint16_t>(feedback + layout::Feedback::LeftMotorSpeed);
            auto right = bjit::guest::Load<std::uint16_t>(feedback + layout::Feedback::RightMotorSpeed);
            if (filter)
            {
                filter->Rumble(it->second.Port, left, right);
            }
            // A port the filter stands a controller on may have none of the host's to rumble.
            if (gamepads)
            {
                gamepads->SetRumble(it->second.Port, left, right);
            }
            bjit::guest::Store(feedback + layout::Feedback::Status, layout::Success);
            event = bjit::guest::Load<Address>(feedback + layout::Feedback::Event);
        }
        if (event)
        {
            static_cast<void>(kernel.SetEvent(event));
        }
        return layout::IOPending;
    }
}
