#pragma once

#include <runner/game/Revision.hpp>

#include <bjit/guest/Memory.hpp>

#include <array>
#include <cstddef>
#include <cstdint>

/// XInput structures the title shares with its library, as XDK 5849 lays them out.
namespace runner::xinput::layout
{
    using bjit::guest::Address;

    /// Connection masks for one XPP_DEVICE_TYPE, one bit per port.
    ///
    /// @note XGetDeviceChanges reads and updates the table at 0x27DD4B through 0x27DD77.
    struct DeviceType
    {
        std::uint32_t CurrentConnected; ///< Ports currently visible after filtering.
        /// Ports whose device came and went again since the last XGetDeviceChanges.
        std::uint32_t ChangeConnected;
        /// The ports XGetDeviceChanges last reported.
        std::uint32_t PreviousConnected;

        /// Guest address of XDEVICE_TYPE_GAMEPAD.
        ///
        /// @note Passed by BLACK at 0xC22C0 and 0xC2308.
        static constexpr game::Address Gamepad{ 0x0027CF4C };
    };

    static_assert(sizeof(DeviceType) == 0xC);

    /// Controller report in the XDK's XINPUT_GAMEPAD order.
    struct Gamepad
    {
        /// Bit mask of held digital controls.
        std::uint16_t Buttons;
        /// From 0 to 255, in AnalogButton order.
        std::array<std::uint8_t, 8> AnalogButtons;
        /// Horizontal left stick displacement, positive right.
        std::int16_t ThumbLX;
        std::int16_t ThumbLY; ///< Vertical left stick displacement, positive up.
        std::int16_t ThumbRX; ///< Horizontal right stick displacement, positive right.
        std::int16_t ThumbRY; ///< Vertical right stick displacement, positive up.

        static constexpr std::uint16_t DpadUp = 0x0001;     ///< Upward directional contact.
        static constexpr std::uint16_t DpadDown = 0x0002;   ///< Downward directional contact.
        static constexpr std::uint16_t DpadLeft = 0x0004;   ///< Left directional contact.
        static constexpr std::uint16_t DpadRight = 0x0008;  ///< Right directional contact.
        static constexpr std::uint16_t Start = 0x0010;      ///< Start button bit in the console report.
        static constexpr std::uint16_t Back = 0x0020;       ///< Back button bit in the console report.
        static constexpr std::uint16_t LeftThumb = 0x0040;  ///< Left stick click.
        static constexpr std::uint16_t RightThumb = 0x0080; ///< Right stick click.
    };

    /// XINPUT_GAMEPAD_A to XINPUT_GAMEPAD_RIGHT_TRIGGER: indexes of the analog buttons.
    enum AnalogButton : std::uint32_t
    {
        A,           ///< Bottom face button pressure.
        B,           ///< Right face button pressure.
        X,           ///< Left face button pressure.
        Y,           ///< Top face button pressure.
        Black,       ///< Right shoulder mapped to Black.
        White,       ///< Left shoulder mapped to White.
        LeftTrigger, ///< Left analogue trigger pressure.
        RightTrigger ///< Right analogue trigger pressure.
    };

    static_assert(offsetof(Gamepad, ThumbLX) == 0xA);
    static_assert(sizeof(Gamepad) == 0x12);

    /// XINPUT_STATE: a packet number, which changes whenever the state does, then the gamepad, 0x16 bytes in all;
    /// written field by field, so that its padding is not.
    struct State
    {
        static constexpr std::uint32_t PacketNumber = 0x0; ///< Byte offset of the state change counter.
        static constexpr std::uint32_t Pad = 0x4;          ///< Byte offset of the packed gamepad report.
    };

    /// Offsets into XINPUT_FEEDBACK, including its trailing XINPUT_RUMBLE.
    ///
    /// @note BLACK clears 0x46 bytes at controller offset 0xD0 (0xC5A54–0xC5A67) and writes speeds at 0x112 and
    ///       0x114 (0xC5F95 and 0xC5FF5).
    struct Feedback
    {
        static constexpr std::uint32_t Status = 0x00; ///< Byte offset of the completion result.
        /// An event set once the output is done, or null.
        static constexpr std::uint32_t Event = 0x04;
        static constexpr std::uint32_t LeftMotorSpeed = 0x42;  ///< Offset of the low-frequency motor request.
        static constexpr std::uint32_t RightMotorSpeed = 0x44; ///< Offset of the high-frequency motor request.
        static constexpr std::uint32_t Size = 0x46;            ///< Bytes cleared by the controller initialization code.
    };

    /// Result for a completed read or feedback record.
    constexpr std::uint32_t Success = 0;
    constexpr std::uint32_t IOPending = 997;           ///< Submission result distinct from the status in the feedback record.
    constexpr std::uint32_t DeviceNotConnected = 1167; ///< Error for a closed handle or a missing controller.
}
