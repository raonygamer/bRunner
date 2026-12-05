#pragma once

#include <brunner/Export.hpp>

#include <array>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <span>

#include <brunner/Input.hpp>

struct SDL_Gamepad;
union SDL_Event;

namespace brunner::platform
{
    // Buttons by where they sit on the pad, not by what they are labelled.
    enum class GamepadButton : std::uint32_t
    {
        South = 1u << 0,
        East = 1u << 1,
        West = 1u << 2,
        North = 1u << 3,
        LeftShoulder = 1u << 4,
        RightShoulder = 1u << 5,
        Back = 1u << 6,
        Start = 1u << 7,
        LeftStick = 1u << 8,
        RightStick = 1u << 9,
        DpadUp = 1u << 10,
        DpadDown = 1u << 11,
        DpadLeft = 1u << 12,
        DpadRight = 1u << 13
    };

    struct GamepadState
    {
        // GamepadButton bits of the buttons held.
        std::uint32_t Buttons = 0;
        // From -32768 to 32767, right and up positive.
        std::int16_t LeftX = 0;
        std::int16_t LeftY = 0;
        std::int16_t RightX = 0;
        std::int16_t RightY = 0;
        // From 0 to 32767.
        std::uint16_t LeftTrigger = 0;
        std::uint16_t RightTrigger = 0;

        bool held(GamepadButton button) const noexcept
        {
            return (Buttons & static_cast<std::uint32_t>(button)) != 0;
        }

        friend bool operator==(const GamepadState&, const GamepadState&) = default;
    };

    // The host's game controllers, on a console's numbered ports: a controller takes the
    // lowest free port as it connects, and keeps it until it disconnects.
    //
    // Opened on the main thread, whose event loop keeps the controllers' state current; the
    // other functions may be called from any thread.
    class BRUNNER_API Gamepads
    {
    public:
        static constexpr std::uint32_t PortCount = 4;

        // Fails with nullptr where the system offers no game controller support.
        static std::unique_ptr<Gamepads> open();
        ~Gamepads();
        Gamepads(const Gamepads&) = delete;
        Gamepads& operator=(const Gamepads&) = delete;

        // Takes in controllers connected and gives up those gone. Returns the ports with a
        // controller, bit n for port n.
        std::uint32_t refresh();

        // The state of the controller on port, if one is there.
        std::optional<GamepadState> state(std::uint32_t port);

        // Runs the controller's low and high frequency motors at these speeds until told
        // otherwise.
        void setRumble(std::uint32_t port, std::uint16_t low, std::uint16_t high);

        // The controller on port, or none, with device 0.
        ControllerInfo info(std::uint32_t port);

        // While on, the controllers' gyroscopes and accelerometers report, as events.
        void setMotionSensors(bool on);

        // Takes the oldest events gathered, at most events.size(), and returns how many.
        std::size_t takeEvents(std::span<ControllerEvent> events);

        // The number the device's driver publishes under key, or 0.
        std::int64_t property(std::uint32_t device, const char* key);

        // Sends the device's driver an effect report, as its kind of controller takes them.
        bool sendEffect(std::uint32_t device, std::span<const std::uint8_t> report);

    private:
        struct Port
        {
            SDL_Gamepad* Gamepad = nullptr;
            std::uint32_t ID = 0;
            ControllerInfo Info;
            // The sensors enabled on it here.
            bool Gyroscope = false;
            bool Accelerometer = false;
            std::uint16_t RumbleLow = 0;
            std::uint16_t RumbleHigh = 0;
            std::chrono::steady_clock::time_point RumbleIssued;
        };

        // The most events kept untaken; older ones give way.
        static constexpr std::size_t EventCapacity = 1024;

        Gamepads() = default;
        void close(Port& port);
        void renewRumble(Port& port);
        // Enables or disables the port's sensors as m_MotionSensors says. Needs the lock.
        void applySensors(Port& port);
        Port* find(std::uint32_t device);
        // Gathers what the event says, on the thread SDL raises it on, which may hold SDL's
        // controller lock: takes no lock but the queue's.
        static bool watch(void* gamepads, SDL_Event* event);
        void push(const ControllerEvent& event);

        std::mutex m_Mutex;
        std::array<Port, PortCount> m_Ports;
        bool m_MotionSensors = false;
        bool m_Watching = false;

        std::mutex m_EventMutex;
        std::array<ControllerEvent, EventCapacity> m_Events;
        std::size_t m_EventFirst = 0;
        std::size_t m_EventCount = 0;
    };
}
