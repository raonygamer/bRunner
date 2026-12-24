#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace runner
{
    /// A key, by where it sits on the keyboard rather than what it types: its usage on the USB HID keyboard page,
    /// which names the keys of a US layout, as 0x04 for A, 0x29 for Escape and 0xE2 for the left Alt.
    using KeyPosition = std::uint16_t;

    /// Independent bits in the state returned by Input::GetMouseButtons.
    enum class MouseButton : std::uint32_t
    {
        Left = 1u << 0,   ///< Primary mouse button.
        Middle = 1u << 1, ///< Wheel or middle button.
        Right = 1u << 2,  ///< Secondary mouse button.
        Back = 1u << 3,   ///< First side button.
        Forward = 1u << 4 ///< Second side button.
    };

    /// What the mouse did since it was last asked: its motion in the device's own counts, right and down
    /// positive, and the wheel's notches, away from the user positive.
    struct MouseMotion
    {
        float X = 0.f;          ///< Relative counts to the right.
        float Y = 0.f;          ///< Relative counts down the screen.
        std::int32_t Wheel = 0; ///< Notches away from the user.
    };

    /// The console's controller as the title reads it: its digital buttons, its analog buttons from 0 to 255 and
    /// its sticks from -32768 to 32767, right and up positive.
    struct ControllerPad
    {
        /// Bit positions in the title's controller report.
        enum Digital : std::uint16_t
        {
            DpadUp = 0x0001,    ///< Upward directional pad contact.
            DpadDown = 0x0002,  ///< Downward directional pad contact.
            DpadLeft = 0x0004,  ///< Left directional pad contact.
            DpadRight = 0x0008, ///< Right directional pad contact.
            Start = 0x0010,     ///< Console Start button.
            Back = 0x0020,      ///< Console Back button.
            LeftThumb = 0x0040, ///< Press on the left stick.
            RightThumb = 0x0080 ///< Press on the right stick.
        };

        /// Indices into ControllerPad::Analog in Xbox report order.
        enum AnalogButton : std::uint32_t
        {
            A,           ///< Green face button.
            B,           ///< Red face button.
            X,           ///< Blue face button.
            Y,           ///< Yellow face button.
            Black,       ///< Black pressure-sensitive button.
            White,       ///< White pressure-sensitive button.
            LeftTrigger, ///< Pressure on the left trigger.
            RightTrigger ///< Pressure on the right trigger.
        };

        /// Digital bits held.
        std::uint16_t Buttons = 0;
        std::array<std::uint8_t, 8> Analog = {}; ///< Pressure on each button, from released (0) to fully pressed (255).
        std::int16_t LeftX = 0;                  ///< Horizontal deflection of the left stick, positive to the right.
        std::int16_t LeftY = 0;                  ///< Vertical deflection of the left stick, positive upward.
        std::int16_t RightX = 0;                 ///< Horizontal deflection of the right stick, positive to the right.
        std::int16_t RightY = 0;                 ///< Vertical deflection of the right stick, positive upward.
    };

    /// The kind of controller a host's is, as far as what it has and how it is labelled go.
    enum class ControllerFamily : std::uint8_t
    {
        Generic, ///< No family-specific layout detected.
        Xbox,    ///< Xbox controls and face labels.
        /// The DualShock 3 and 4.
        PlayStation,
        DualSense, ///< PlayStation layout with DualSense effects.
        Nintendo   ///< Nintendo face button arrangement.
    };

    /// A host's controller: its device, which names this one connection of it, and what it has. Device 0 is none.
    struct ControllerInfo
    {
        std::uint32_t Device = 0; ///< Identifier for this connection, or zero for an empty port.
        /// Button layout used for prompts and device-specific effects.
        ControllerFamily Family = ControllerFamily::Generic;
        std::uint32_t Touchpads = 0; ///< Number of independent touch surfaces reported by the host.
    };

    /// Something a host's controller did, as it happened.
    struct ControllerEvent
    {
        /// Selects which payload fields describe this event.
        enum class Kind : std::uint8_t
        {
            /// A button went down. Extra buttons go down as ExtraButton too.
            ButtonDown,
            /// A stick or trigger was pushed past half way: Value is its position, from -32768 to 32767.
            Axis,
            /// A finger touched the touchpad or moved on it, Value its index; or the touchpad was pressed down,
            /// Value -1.
            Touch,
            /// That finger left, or the press let go.
            ReleaseTouch,
            /// The controller disconnected: its device names no controller from now on.
            Removed,
            /// One of the buttons the console's controller does not have went down or up, as Down says: Value is
            /// its Extra.
            ExtraButton,
            /// Gyroscope sample in radians per second about the controller axes.
            AngularVelocity,
            Acceleration ///< Accelerometer sample in metres per second squared along the controller axes.
        };

        /// Controls outside the console report, encoded in ControllerEvent::Value.
        enum Extra : std::int32_t
        {
            Touchpad,     ///< Mechanical press on the touch surface.
            Misc,         ///< Additional system or share button.
            RightPaddle1, ///< First rear control on the right.
            LeftPaddle1,  ///< First rear control on the left.
            RightPaddle2, ///< Second rear control on the right.
            LeftPaddle2   ///< Second rear control on the left.
        };

        Kind Type = Kind::ButtonDown; ///< Selects the meaning of Value, Down and Reading.
        std::uint32_t Device = 0;     ///< Connection that produced the event, even for a removal notification.
        std::int32_t Value = 0;       ///< Axis position, touch index or extra button code as specified by Type.
        bool Down = false;            ///< Extra button state, or the start of a finger contact (false on motion).
        /// Sensor components, or normalized touch X, Y and pressure with the origin at the upper left.
        std::array<float, 3> Reading = {};
        /// Sample time on the sensor clock for motion sensors or the host event clock for finger contacts.
        /// Zero when no timestamp is available. Only compare times within the same stream.
        std::uint64_t Nanoseconds = 0;
    };

    /// Intercepts the connection, input and vibration seen by the title.
    ///
    /// @note Calls run serially on title threads. A filter can present a virtual controller on an empty port.
    class ControllerFilter
    {
    public:
        /// Decides which ports the title can open.
        ///
        /// @param port Zero-based console port.
        /// @param controller Whether a host controller occupies this port.
        /// @return True to present a controller to the title.
        virtual bool IsConnected(std::uint32_t port, bool controller) noexcept = 0;

        /// Adjusts the report just before the title reads it.
        ///
        /// @param port Zero-based console port.
        /// @param pad Mutable host report, initially neutral for a virtual controller.
        virtual void Filter(std::uint32_t port, ControllerPad& pad) noexcept = 0;

        /// Adjusts motor speeds before the host receives the request.
        ///
        /// @param port Zero-based console port.
        /// @param low Low-frequency motor speed from 0 to 65535.
        /// @param high High-frequency motor speed from 0 to 65535.
        virtual void Rumble(std::uint32_t port, std::uint16_t& low, std::uint16_t& high) noexcept = 0;

    protected:
        /// Leaves destruction to the module that installed the filter.
        ~ControllerFilter() = default;
    };

    /// Exposes host input and the controllers presented to the title.
    ///
    /// @note Owned by bRunner and callable from any thread. Without a window the keyboard and mouse stay idle.
    class Input
    {
    public:
        /// Checks which window receives keyboard input.
        ///
        /// @return True when the title has keyboard focus.
        virtual bool IsFocused() const noexcept = 0;

        /// Samples a physical key independent of the user's layout.
        ///
        /// @param position Physical key on the USB HID keyboard page.
        /// @return False when released or unfocused.
        virtual bool IsKeyHeld(KeyPosition position) const noexcept = 0;

        /// Translates a key using the user's unshifted keyboard layout.
        ///
        /// @param position Physical key on the USB HID keyboard page.
        /// @return The lowercase character or zero for a nonprinting key.
        virtual char32_t KeyCharacter(KeyPosition position) const noexcept = 0;

        /// Samples held buttons without consuming motion.
        ///
        /// @return A mask of MouseButton bits.
        virtual std::uint32_t GetMouseButtons() const noexcept = 0;

        /// Drains accumulated relative motion and wheel input.
        ///
        /// @return Counts since the preceding call.
        virtual MouseMotion TakeMouseMotion() noexcept = 0;

        /// While captured, the pointer is hidden and held in the window, which still reports its motion, as games
        /// that turn their view with the mouse need; captured only while the window has the focus.
        ///
        /// @param captured Whether to request relative motion and hide the pointer while focused.
        virtual void SetMouseCaptured(bool captured) noexcept = 0;

        /// Maps the cursor into the fitted picture.
        ///
        /// @return Coordinates from zero to one, extended into the bars, or no value outside the window.
        virtual std::optional<std::array<float, 2>> GetPointer() const noexcept = 0;

        /// Controls the system pointer while the mouse is free.
        ///
        /// @param shown Whether the uncaptured pointer should be visible.
        virtual void SetCursorShown(bool shown) noexcept = 0;

        /// Installs a PNG cursor whose hot spot is its top left corner.
        ///
        /// @param path Image filename or an empty string for the system cursor.
        /// @param height Longest opaque side as a fraction of picture height.
        /// @return False on a read failure, leaving the system cursor in use.
        virtual bool SetCursorImage(std::string_view path, float height) noexcept = 0;

        /// Enables or stops collecting input method text without changing raw key states.
        ///
        /// @note Backspace and Enter produce `U'\b'` and `U'\r'`, including repeats. Ctrl+V and
        ///       Shift+Insert submit the first clipboard line while a focused editor is active.
        /// @param on True to start collecting events and false to stop.
        virtual void SetTextInput(bool on) noexcept = 0;

        /// Removes the oldest character typed while text input was enabled.
        ///
        /// @return The character, or no value for an empty queue.
        virtual std::optional<char32_t> TakeText() noexcept = 0;

        /// Replaces the controller filter.
        ///
        /// @note When this returns the previous filter can be destroyed.
        /// @param filter Borrowed filter, or null to restore unfiltered reports.
        virtual void SetControllerFilter(ControllerFilter* filter) noexcept = 0;

        /// Inspects the host controller assigned to a console port.
        ///
        /// @param port Zero-based console port.
        /// @return Connection details with a zero device ID for an empty port.
        virtual ControllerInfo Controller(std::uint32_t port) const noexcept = 0;

        /// While on, the controllers' gyroscopes and accelerometers report, as events.
        ///
        /// @param on True to start collecting events and false to stop.
        virtual void SetMotionSensors(bool on) noexcept = 0;

        /// Drains the oldest available events from the bounded queue.
        ///
        /// @param events Destination for events in arrival order.
        /// @return The number written, at most the size of @p events.
        virtual std::size_t TakeControllerEvents(std::span<ControllerEvent> events) noexcept = 0;

        /// The number device's driver publishes under key, or 0: what it tells beyond the controller's state, as
        /// a DualSense's "black.dualsense.trigger_feedback", whose bits 0 and 1 are set while the left and right
        /// triggers push back, and 2 and 3 while they are held against it.
        ///
        /// @param device Connection ID returned by Controller.
        /// @param key Driver-defined property name.
        /// @return The driver's integer value or zero if unavailable.
        virtual std::int64_t ControllerProperty(std::uint32_t device, std::string_view key) const noexcept = 0;

        /// Sends device's driver an effect report, laid out as its family's driver takes them.
        ///
        /// @param device Connection ID returned by Controller.
        /// @param report Bytes in the driver's effect report format.
        /// @return Whether the host accepted the report.
        virtual bool SendControllerEffect(std::uint32_t device, std::span<const std::uint8_t> report) noexcept = 0;

    protected:
        /// Leaves destruction of the host input service to bRunner.
        ~Input() = default;
    };
}
