#include "platform/android/Waydroid.hpp"

#include <runner/Log.hpp>

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <fcntl.h>
#include <string_view>
#include <sys/stat.h>
#include <sys/system_properties.h>
#include <unistd.h>

namespace runner::platform::waydroid
{
    bool IsActive() noexcept
    {
        static const bool Active = []
        {
            char brand[PROP_VALUE_MAX] = {};
            __system_property_get("ro.product.brand", brand);
            return std::string_view(brand) == "waydroid";
        }();
        return Active;
    }

    bool HasBrokenAccelerationStructureBuilds() noexcept
    {
        char bridge[PROP_VALUE_MAX] = {};
        char host[PROP_VALUE_MAX] = {};
        char version[PROP_VALUE_MAX] = {};
        __system_property_get("ro.dalvik.vm.native.bridge", bridge);
        __system_property_get("ro.dalvik.vm.isa.arm64", host);
        __system_property_get("ro.ndk_translation.version", version);
        return IsActive() && std::string_view(host) == "x86_64" &&
               std::string_view(bridge) == "libndk_translation.so" && std::string_view(version) == "0.2.3";
    }

    bool SendEffect(SDL_Gamepad* gamepad, std::span<const std::uint8_t> report)
    {
        constexpr std::size_t PayloadSize = 47;
        if (!IsActive() || report.size() != PayloadSize || SDL_GetGamepadVendor(gamepad) != 0x054C || SDL_GetGamepadProduct(gamepad) != 0x0CE6)
            return false;

        // Waydroid forwards evdev input without an Android USB device. The host
        // can expose the matching hidraw output to this app alone. Reopen on
        // changed effects so unplugging never leaves a stale handle in the port.
        const int output = open("/dev/brunner-dualsense", O_WRONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
        if (output < 0)
            return false;
        std::array<std::uint8_t, PayloadSize + 1> packet{ 0x02 };
        std::ranges::copy(report, packet.begin() + 1);
        struct stat info{};
        const bool sent = fstat(output, &info) == 0 && S_ISCHR(info.st_mode) && info.st_uid == getuid() && write(output, packet.data(), packet.size()) == static_cast<ssize_t>(packet.size());
        close(output);
        static std::atomic_flag Reported;
        if (sent && !Reported.test_and_set(std::memory_order_relaxed))
            LogLine("platform: DualSense USB effects active through Waydroid");
        return sent;
    }
}
