#pragma once

#include <runner/Export.hpp>

#include <runner/platform/Gamepads.hpp>
#include <runner/xinput/XInputLayout.hpp>

#include <runner/Input.hpp>

#include <bjit/guest/HostCall.hpp>
#include <bjit/guest/Machine.hpp>
#include <bkrnl/Kernel.hpp>

#include <array>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace runner::xinput
{
    /// The replacement of the title's XInput library. Binds every entry of the library the title reaches to host
    /// functions over the platform's game controllers, so that none of the library's own code, which drives the
    /// console's USB host controller, runs.
    ///
    /// Gamepads are the one device type: the host's controllers on the console's four ports, read as the
    /// console's controller with its analog face buttons, the left shoulder as White and the right as Black,
    /// through the filter a module may set. Feedback completes as it is set.
    class RUNNER_API XInput
    {
    public:
        /// Binds console ports to the host's input sources.
        ///
        /// @param guestMachine Machine running the title.
        /// @param guestKernel Kernel allocating device handles and signaling events.
        /// @param hostGamepads Optional controller backend, absent on systems without controller support.
        XInput(bjit::guest::Machine& guestMachine, bkrnl::Kernel& guestKernel, platform::Gamepads* hostGamepads);
        /// Stops the title first, so that no title thread is inside a replacement.
        ~XInput();
        /// Keeps each set of guest bindings under a single owner.
        XInput(const XInput&) = delete;
        /// Keeps each set of guest bindings under a single owner.
        XInput& operator=(const XInput&) = delete;

        /// Replaces the borrowed input filter under the port lock.
        ///
        /// @param controllerFilter Filter to run on title threads, or null for direct input.
        void SetFilter(ControllerFilter* controllerFilter) noexcept;

    private:
        /// Report history associated with one open guest handle.
        struct Device
        {
            std::uint32_t Port = 0;         ///< Zero-based controller slot selected at open.
            std::uint32_t PacketNumber = 0; ///< Sequence incremented when the filtered report changes.
            layout::Gamepad Last{};         ///< Most recent report used for change detection.
        };

        /// Replaces an XDK stdcall entry and records it for removal at shutdown.
        ///
        /// @param address Entry point in the running release.
        /// @param argumentCount Stack arguments popped on return.
        /// @param function Host implementation called on the title thread.
        void Bind(bjit::guest::Address address, std::uint32_t argumentCount, bjit::guest::HostFunction function);
        /// Queries the filtered port state while holding the device lock.
        ///
        /// @param port Zero-based slot.
        /// @param controller Physical connection state.
        /// @return Whether the title should see a controller.
        bool IsConnected(std::uint32_t port, bool controller) const noexcept;
        /// Updates the guest device table while holding the device lock.
        ///
        /// @return One bit per connected port after filtering.
        std::uint32_t RefreshGamepads();
        /// Writes a filtered controller report without touching structure padding.
        ///
        /// @param handle Device address returned by XInputOpen.
        /// @param state Guest destination for XINPUT_STATE.
        /// @return Success or DeviceNotConnected for a closed handle or absent port.
        std::uint32_t GetState(bjit::guest::Address handle, bjit::guest::Address state);
        /// Issues filtered rumble and completes the feedback record before signaling its event.
        ///
        /// @param handle Device address returned by XInputOpen.
        /// @param feedback Guest XINPUT_FEEDBACK to read and acknowledge.
        /// @return IOPending on submission, or DeviceNotConnected if the handle or port is gone.
        std::uint32_t SetState(bjit::guest::Address handle, bjit::guest::Address feedback);

        bjit::guest::Machine& machine;           ///< Installs and removes the title's library bindings.
        bkrnl::Kernel& kernel;                   ///< Supplies device handle storage and feedback events.
        platform::Gamepads* gamepads;            ///< Physical input source, null when unavailable.
        std::vector<bjit::guest::Address> bound; ///< Guest entry points to unbind after the title stops.

        std::mutex mutex;                   ///< Serializes port updates, handle lifetime and filter calls.
        bool initialized = false;           ///< Whether the title has initialized the device table.
        ControllerFilter* filter = nullptr; ///< Module callback borrowed until replaced under the lock.
        /// Handles are pool blocks, so that each is a distinct title address; keyed by it.
        std::unordered_map<bjit::guest::Address, Device> devices;
    };
}
