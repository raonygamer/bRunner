#pragma once

#include <cstdint>
#include <span>

struct SDL_Gamepad;

/// Input connections supplied by Waydroid's Linux host.
namespace runner::platform::waydroid
{
    /// @return Whether Android is running in a Waydroid container.
    bool IsActive() noexcept;

    /// Writes a USB DualSense output report when the host forwarded a separate output node.
    ///
    /// @param gamepad Connected Android input device.
    /// @param report SDL DualSense effects payload, without its USB report ID.
    /// @return Whether the controller accepted the complete report.
    bool SendEffect(SDL_Gamepad* gamepad, std::span<const std::uint8_t> report);
}
