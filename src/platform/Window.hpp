#pragma once

#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

struct SDL_Window;

namespace brunner::platform
{
    struct PixelSize
    {
        std::uint32_t Width = 0;
        std::uint32_t Height = 0;
    };

    // The window bRunner shows the title in, and the event loop that serves it. SDL3
    // underneath; nothing outside the platform layer sees SDL.
    //
    // Created, run and destroyed on the main thread. pixelSize and stop may be called from
    // any thread, such as the title's render thread.
    class Window
    {
    public:
        // Fails with nullptr where there is no display to open a window on.
        static std::unique_ptr<Window> create(std::string_view title, PixelSize size);

        ~Window();
        Window(const Window&) = delete;
        Window& operator=(const Window&) = delete;

        // The instance extensions a Vulkan surface for the window needs.
        std::vector<const char*> vulkanInstanceExtensions() const;
        // A surface for the window on instance, or VK_NULL_HANDLE. The caller destroys it.
        VkSurfaceKHR createVulkanSurface(VkInstance instance) const;

        // Shows title in the window's title bar. On the main thread.
        void setTitle(std::string_view title);

        // The size of the window's drawable area, zero while minimized.
        PixelSize pixelSize() const noexcept;

        // Whether the window has the keyboard's focus and is not minimized, or has not had
        // the focus yet. From any thread.
        bool focused() const noexcept
        {
            return m_Focused.load(std::memory_order_relaxed);
        }

        // Handles the window's events until stop is called or the user closes the window.
        // Returns true when the user closed it.
        bool run();
        // Makes run return.
        void stop();

    private:
        Window(SDL_Window* window, std::uint32_t stopEvent) noexcept;
        void updatePixelSize() noexcept;
        void updateFocus() noexcept;

        SDL_Window* m_Window;
        std::uint32_t m_StopEvent;
        std::atomic<std::uint64_t> m_PixelSize{ 0 };
        std::atomic<bool> m_Focused{ true };
        // On the main thread.
        bool m_HadFocus = false;
    };
}
