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
    // The replacement of the title's XInput library. Binds every entry of the library the
    // title reaches to host functions over the platform's game controllers, so that none
    // of the library's own code, which drives the console's USB host controller, runs.
    //
    // Gamepads are the one device type: the host's controllers on the console's four
    // ports, read as the console's controller with its analog face buttons, the left
    // shoulder as White and the right as Black, through the filter a module may set.
    // Feedback completes as it is set.
    class RUNNER_API XInput
    {
    public:
        // gamepads may be null, where the system has none: no controller is ever connected.
        XInput(bjit::guest::Machine& recompiler, bkrnl::Kernel& kernel, platform::Gamepads* gamepads);
        // Stops the title first, so that no title thread is inside a replacement.
        ~XInput();
        XInput(const XInput&) = delete;
        XInput& operator=(const XInput&) = delete;

        // As Input::setControllerFilter.
        void setFilter(ControllerFilter* filter) noexcept;

    private:
        struct Device
        {
            std::uint32_t Port = 0;
            std::uint32_t PacketNumber = 0;
            layout::Gamepad Last{};
        };

        void bind(bjit::guest::Address address, std::uint32_t argumentCount, bjit::guest::HostFunction function);
        // Whether the title sees a controller on port, where controller says whether the
        // host has one there. Needs the lock.
        bool connected(std::uint32_t port, bool controller) const noexcept;
        // The ports the title sees a controller on now, kept in the library's table as the
        // library keeps it. Needs the lock.
        std::uint32_t refreshGamepads();
        std::uint32_t getState(bjit::guest::Address handle, bjit::guest::Address state);
        std::uint32_t setState(bjit::guest::Address handle, bjit::guest::Address feedback);

        bjit::guest::Machine& m_Recompiler;
        bkrnl::Kernel& m_Kernel;
        platform::Gamepads* m_Gamepads;
        std::vector<bjit::guest::Address> m_Bound;

        std::mutex m_Mutex;
        bool m_Initialized = false;
        ControllerFilter* m_Filter = nullptr;
        // Handles are pool blocks, so that each is a distinct title address; keyed by it.
        std::unordered_map<bjit::guest::Address, Device> m_Devices;
    };
}
