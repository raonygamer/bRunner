#pragma once

#include <cstdint>
#include <span>

struct SDL_Gamepad;

/// Capabilities of the Waydroid container and its Linux host.
namespace runner::platform::waydroid
{
    /// @return Whether Android is running in a Waydroid container.
    bool IsActive() noexcept;

    /// Checks for the ARM64 bridge that clears Vulkan scratch and geometry device addresses.
    ///
    /// @return True for the affected translation version on x86-64 Waydroid.
    bool HasBrokenAccelerationStructureBuilds() noexcept;

    /// Writes a USB DualSense output report when the host forwarded a separate output node.
    ///
    /// @param gamepad Connected Android input device.
    /// @param report SDL DualSense effects payload, without its USB report ID.
    /// @return Whether the controller accepted the complete report.
    bool SendEffect(SDL_Gamepad* gamepad, std::span<const std::uint8_t> report);
}
