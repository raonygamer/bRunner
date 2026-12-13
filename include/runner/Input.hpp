#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace runner
{
    // A key, by where it sits on the keyboard rather than what it types: its usage on the
    // USB HID keyboard page, which names the keys of a US layout, as 0x04 for A, 0x29 for
    // Escape and 0xE2 for the left Alt.
    using KeyPosition = std::uint16_t;

    // The mouse's buttons, as bits.
    enum class MouseButton : std::uint32_t
    {
        Left = 1u << 0,
        Middle = 1u << 1,
        Right = 1u << 2,
        Back = 1u << 3,
        Forward = 1u << 4
    };

    // What the mouse did since it was last asked: its motion in the device's own counts,
    // right and down positive, and the wheel's notches, away from the user positive.
    struct MouseMotion
    {
        float X = 0.f;
        float Y = 0.f;
        std::int32_t Wheel = 0;
    };

    // The console's controller as the title reads it: its digital buttons, its analog
    // buttons from 0 to 255 and its sticks from -32768 to 32767, right and up positive.
    struct ControllerPad
    {
        enum Digital : std::uint16_t
        {
            DpadUp = 0x0001,
            DpadDown = 0x0002,
            DpadLeft = 0x0004,
            DpadRight = 0x0008,
            Start = 0x0010,
            Back = 0x0020,
            LeftThumb = 0x0040,
            RightThumb = 0x0080
        };

        // Indexes of Analog.
        enum AnalogButton : std::uint32_t
        {
            A,
            B,
            X,
            Y,
            Black,
            White,
            LeftTrigger,
            RightTrigger
        };

        // Digital bits held.
        std::uint16_t Buttons = 0;
        std::array<std::uint8_t, 8> Analog = {};
        std::int16_t LeftX = 0;
        std::int16_t LeftY = 0;
        std::int16_t RightX = 0;
        std::int16_t RightY = 0;
    };

    // The kind of controller a host's is, as far as what it has and how it is labelled go.
    enum class ControllerFamily : std::uint8_t
    {
        Generic,
        Xbox,
        // The DualShock 3 and 4.
        PlayStation,
        DualSense,
        Nintendo
    };

    // A host's controller: its device, which names this one connection of it, and what it
    // has. Device 0 is none.
    struct ControllerInfo
    {
        std::uint32_t Device = 0;
        ControllerFamily Family = ControllerFamily::Generic;
        std::uint32_t Touchpads = 0;
    };

    // Something a host's controller did, as it happened.
    struct ControllerEvent
    {
        enum class Kind : std::uint8_t
        {
            // A button went down. Extra buttons go down as ExtraButton too.
            ButtonDown,
            // A stick or trigger was pushed past half way: Value is its position, from -32768
            // to 32767.
            Axis,
            // A finger touched the touchpad or moved on it, Value its index; or the touchpad
            // was pressed down, Value -1.
            Touch,
            // That finger left, or the press let go.
            ReleaseTouch,
            // The controller disconnected: its device names no controller from now on.
            Removed,
            // One of the buttons the console's controller does not have went down or up, as
            // Down says: Value is its Extra.
            ExtraButton,
            // While the motion sensors are on: the gyroscope's reading, in radians a second
            // about the controller's x, y and z axes; and the accelerometer's, in metres a
            // second squared along them. As SDL's sensors are laid out.
            AngularVelocity,
            Acceleration
        };

        enum Extra : std::int32_t
        {
            Touchpad,
            Misc,
            RightPaddle1,
            LeftPaddle1,
            RightPaddle2,
            LeftPaddle2
        };

        Kind Type = Kind::ButtonDown;
        std::uint32_t Device = 0;
        std::int32_t Value = 0;
        bool Down = false;
        std::array<float, 3> Reading = {};
        // When the reading was taken, in nanoseconds of a clock of the controller's own.
        std::uint64_t Nanoseconds = 0;
    };

    // Changes the controllers the title sees, as a module sets it: it may stand a controller
    // on a port, and change what the title reads from one and the rumble it asks of one.
    // Called on the title's threads, as the title uses its controllers, one call at a time.
    class ControllerFilter
    {
    public:
        // Whether port shows a controller to the title, where controller says whether one
        // of the host's is on it.
        virtual bool IsConnected(std::uint32_t port, bool controller) noexcept = 0;

        // Changes pad, what the title reads from the controller on port: the host's, or none
        // held where connected stood one there.
        virtual void Filter(std::uint32_t port, ControllerPad& pad) noexcept = 0;

        // Changes the speeds the title runs the low and high frequency motors of the
        // controller on port at, from 0 to 65535.
        virtual void Rumble(std::uint32_t port, std::uint16_t& low, std::uint16_t& high) noexcept = 0;

    protected:
        ~ControllerFilter() = default;
    };

    // The keyboard and mouse at the title's window, and the controllers as the title reads
    // them. bRunner's own; modules call it from any thread. Without a window nothing is held
    // and the mouse never moves.
    class Input
    {
    public:
        // Whether the window has the keyboard: nothing is held while it does not.
        virtual bool IsFocused() const noexcept = 0;

        // Whether the key at position is held.
        virtual bool IsKeyHeld(KeyPosition position) const noexcept = 0;

        // The character the key at position types on the user's keyboard layout without Shift,
        // a lowercase letter for a letter key, or 0 for a key that types none, as Shift.
        virtual char32_t KeyCharacter(KeyPosition position) const noexcept = 0;

        // The MouseButton bits held.
        virtual std::uint32_t GetMouseButtons() const noexcept = 0;

        // What the mouse did since this was last called, which it then forgets.
        virtual MouseMotion TakeMouseMotion() noexcept = 0;

        // While captured, the pointer is hidden and held in the window, which still reports
        // its motion, as games that turn their view with the mouse need; captured only while
        // the window has the focus.
        virtual void SetMouseCaptured(bool captured) noexcept = 0;

        // Where the pointer is over the title's picture, from 0 to 1 across it and down it,
        // beyond those over the bars beside it; none while it is outside the window or there
        // is no window.
        virtual std::optional<std::array<float, 2>> GetPointer() const noexcept = 0;

        // Whether the pointer shows over the window, while it is not captured.
        virtual void SetCursorShown(bool shown) noexcept = 0;

        // Shows the pointer as the PNG image at path, its hot spot at its top left corner,
        // scaled so that the larger side of what is opaque in it spans height of the
        // picture's height; or as the system's own, with an empty path. False where the
        // image could not be read, which leaves the system's.
        virtual bool SetCursorImage(std::string_view path, float height) noexcept = 0;

        // While on, what the keys type is gathered, as the system's input method makes it,
        // with Backspace as U'\b' and Enter as U'\r', each as it repeats; the keys' presses
        // still show in IsKeyHeld.
        virtual void SetTextInput(bool on) noexcept = 0;

        // The next character typed while text input is on, oldest first.
        virtual std::optional<char32_t> TakeText() noexcept = 0;

        // Sets the filter the title's controllers go through, or none. Once it returns, the
        // filter it replaced is no longer called.
        virtual void SetControllerFilter(ControllerFilter* filter) noexcept = 0;

        // The host's controller on port, as the title reads it, or none.
        virtual ControllerInfo Controller(std::uint32_t port) const noexcept = 0;

        // While on, the controllers' gyroscopes and accelerometers report, as events.
        virtual void SetMotionSensors(bool on) noexcept = 0;

        // Takes the oldest of the controllers' events, at most events.size(), and returns
        // how many. Kept from when bRunner starts, the most recent thousand or so.
        virtual std::size_t TakeControllerEvents(std::span<ControllerEvent> events) noexcept = 0;

        // The number device's driver publishes under key, or 0: what it tells beyond the
        // controller's state, as a DualSense's "black.dualsense.trigger_feedback", whose
        // bits 0 and 1 are set while the left and right triggers push back, and 2 and 3
        // while they are held against it.
        virtual std::int64_t ControllerProperty(std::uint32_t device, std::string_view key) const noexcept = 0;

        // Sends device's driver an effect report, laid out as its family's driver takes them.
        virtual bool SendControllerEffect(std::uint32_t device, std::span<const std::uint8_t> report) noexcept = 0;

    protected:
        ~Input() = default;
    };
}
