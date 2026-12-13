#pragma once

#include <runner/Export.hpp>

#include <array>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <span>

#include <runner/Input.hpp>

struct SDL_Gamepad;
union SDL_Event;

namespace runner::platform
{
    /// Button masks by physical position, independent of printed labels.
    enum class GamepadButton : std::uint32_t
    {
        South = 1u << 0,         ///< Bottom face button.
        East = 1u << 1,          ///< Right face button.
        West = 1u << 2,          ///< Left face button.
        North = 1u << 3,         ///< Top face button.
        LeftShoulder = 1u << 4,  ///< Left bumper above the trigger.
        RightShoulder = 1u << 5, ///< Right bumper above the trigger.
        Back = 1u << 6,          ///< Central Back or Select control.
        Start = 1u << 7,         ///< Central Start or Menu control.
        LeftStick = 1u << 8,     ///< Press on the left thumbstick.
        RightStick = 1u << 9,    ///< Press on the right thumbstick.
        DpadUp = 1u << 10,       ///< Upward directional pad contact.
        DpadDown = 1u << 11,     ///< Downward directional pad contact.
        DpadLeft = 1u << 12,     ///< Left directional pad contact.
        DpadRight = 1u << 13     ///< Right directional pad contact.
    };

    /// Simultaneous digital, stick and trigger readings for one port.
    struct GamepadState
    {
        std::uint32_t Buttons = 0;      ///< Combined GamepadButton masks for all held buttons.
        std::int16_t LeftX = 0;         ///< Left stick from -32768 to 32767, positive to the right.
        std::int16_t LeftY = 0;         ///< Left stick from -32768 to 32767, positive upwards.
        std::int16_t RightX = 0;        ///< Right stick from -32768 to 32767, positive to the right.
        std::int16_t RightY = 0;        ///< Right stick from -32768 to 32767, positive upwards.
        std::uint16_t LeftTrigger = 0;  ///< Left trigger pressure from 0 to 32767.
        std::uint16_t RightTrigger = 0; ///< Right trigger pressure from 0 to 32767.

        /// Tests a physical button in this sample.
        ///
        /// @param button Button mask to test.
        /// @return True if any requested bit is set.
        bool Held(GamepadButton button) const noexcept
        {
            return (Buttons & static_cast<std::uint32_t>(button)) != 0;
        }

        /// Compares two samples for changes.
        ///
        /// @return True when the button and axis readings all match.
        friend bool operator==(const GamepadState&, const GamepadState&) = default;
    };

    /// Assigns each newly connected controller to the lowest free console port until it disconnects.
    ///
    /// @note Open on the main thread, whose event loop keeps readings current. Other operations can run on any
    ///       thread.
    class RUNNER_API Gamepads
    {
    public:
        /// Maximum number of connected controllers presented to the title.
        static constexpr std::uint32_t PortCount = 4;

        /// Starts controller input and installs the event watch.
        ///
        /// @return Controller service or null when the gamepad subsystem is unavailable. Polling remains
        ///         available if the watch fails.
        static std::unique_ptr<Gamepads> Open();
        /// Unregisters the event watch before closing the controllers and releasing the SDL subsystem.
        ~Gamepads();
        /// Prevents copying ownership of the controllers and event registration.
        Gamepads(const Gamepads&) = delete;
        /// Keeps the registered event receiver at a stable address.
        Gamepads& operator=(const Gamepads&) = delete;

        /// Releases disconnected controllers and attempts to open new ones.
        ///
        /// @return Occupancy mask with bit n set for each occupied zero-based port n.
        std::uint32_t Refresh();

        /// Reads the controller and renews an active rumble when due.
        ///
        /// @param port Zero-based console port.
        /// @return Latest sample, or no value for an empty or invalid port.
        std::optional<GamepadState> State(std::uint32_t port);

        /// Sets the motor speeds, ignoring invalid ports, empty ports and unsupported requests.
        ///
        /// @param port Zero-based console port.
        /// @param low Low-frequency motor speed from 0 to 65535.
        /// @param high High-frequency motor speed from 0 to 65535.
        /// @note Continued polling with State() keeps a nonzero rumble active.
        void SetRumble(std::uint32_t port, std::uint16_t low, std::uint16_t high);

        /// Identifies the physical controller assigned to a port.
        ///
        /// @param port Zero-based console port.
        /// @return Device and capabilities, with device zero for an empty or invalid port.
        ControllerInfo Info(std::uint32_t port);

        /// Requests motion events on current and future controllers, leaving sensors enabled by others alone.
        ///
        /// @param on True to request readings from available gyroscopes and accelerometers.
        void SetMotionSensors(bool on);

        /// Drains as many queued controller events as fit in the destination.
        ///
        /// @param buffer Storage for the events removed from the queue.
        /// @return Number of events copied, oldest first.
        std::size_t TakeEvents(std::span<ControllerEvent> buffer);

        /// Reads a numeric joystick property from the host driver.
        ///
        /// @param device Connection identifier returned in ControllerInfo.
        /// @param key Null-terminated driver property name.
        /// @return Property value, or zero for a missing device or unavailable property.
        std::int64_t Property(std::uint32_t device, const char* key);

        /// Passes a device-specific effect report to the controller driver.
        ///
        /// @param device Connection identifier returned in ControllerInfo.
        /// @param report Nonempty report bytes in the format required by this controller.
        /// @return True if the device accepted the report. False for a missing device, an empty or oversized
        ///         report, or a driver error.
        bool SendEffect(std::uint32_t device, std::span<const std::uint8_t> report);

    private:
        /// Open controller and output state retained for one connection.
        struct Port
        {
            SDL_Gamepad* Gamepad = nullptr; ///< Owned SDL handle, null while the port is vacant.
            std::uint32_t ID = 0;           ///< SDL instance identifier for this connection, zero while vacant.
            ControllerInfo Info;            ///< Family and capabilities reported at connection time.
            bool Gyroscope = false;         ///< Whether this service enabled the angular velocity sensor.
            bool Accelerometer = false;     ///< Whether this service enabled the acceleration sensor.
            std::uint16_t RumbleLow = 0;    ///< Low-frequency motor speed to renew when polled.
            std::uint16_t RumbleHigh = 0;   ///< High-frequency motor speed to renew when polled.
            /// Time of the last motor request, used to schedule renewal.
            std::chrono::steady_clock::time_point RumbleIssued;
        };

        /// Maximum backlog before new events displace the oldest unread events.
        static constexpr std::size_t EventCapacity = 1024;

        /// Creates empty ports and an empty event queue before registering the SDL watch.
        Gamepads() = default;
        /// Releases the SDL handle and clears all per-connection state.
        ///
        /// @param port Slot to return to the free pool.
        void Close(Port& port);
        /// Sends the stored motor speeds with a fresh timeout, or stops both motors at zero.
        ///
        /// @param port Occupied slot whose motor settings to send.
        void RenewRumble(Port& port);
        /// Applies the current motion sensor preference to a port.
        ///
        /// @param port Slot to update, ignored if vacant.
        /// @note Requires the port mutex. Only sensors enabled here are disabled here.
        void ApplySensors(Port& port);
        /// Locates an open controller by connection identifier.
        ///
        /// @param device Connection identifier returned in ControllerInfo.
        /// @return Matching port, or null if the controller has gone away.
        /// @note Hold the port mutex while looking up and using the result.
        Port* Find(std::uint32_t device);
        /// Translates SDL gamepad events into queued controller notifications.
        ///
        /// @param gamepads Live Gamepads instance registered with SDL.
        /// @param event SDL event borrowed for this callback.
        /// @return Always true, leaving normal SDL event delivery intact.
        /// @note Runs on the thread that raised the event. SDL may already hold its controller lock, so only the
        ///       event mutex can be taken here.
        static bool Watch(void* gamepads, SDL_Event* event);
        /// Appends a notification and drops the oldest unread event if the queue is full.
        ///
        /// @param event Notification to copy into the queue.
        void Push(const ControllerEvent& event);

        std::mutex mutex; ///< Protects controller lifetimes, port state and the sensor preference.
        /// Stable slots indexed by console port.
        std::array<Port, PortCount> ports;
        bool motionSensors = false; ///< Whether to request gyroscope and accelerometer readings on connection.
        bool watching = false;      ///< Whether the SDL event watch must be removed at shutdown.

        std::mutex eventMutex; ///< Protects the event queue independently of the controller handles.
        /// Circular queue shared by the SDL watch and consumers.
        std::array<ControllerEvent, EventCapacity> events;
        std::size_t eventFirst = 0; ///< Index of the oldest unread event.
        std::size_t eventCount = 0; ///< Number of unread events, bounded by EventCapacity.
    };
}
