#pragma once

#include <runner/Export.hpp>

#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct SDL_Window;
struct SDL_Surface;
struct SDL_Cursor;

namespace runner::platform
{
    struct PixelSize
    {
        std::uint32_t Width = 0;
        std::uint32_t Height = 0;

        friend auto operator<=>(const PixelSize&, const PixelSize&) = default;
    };

    // A display the window can show on.
    // The HDR the window's display shows, as the system reports it.
    struct WindowHDR
    {
        // Whether it shows more than SDR's white.
        bool Enabled = false;
        // SDR's white in units of 80 nits, where the system says; 1 where it does not.
        float SDRWhite = 1.f;
        // The most it shows over SDR's white; 1 without HDR.
        float Headroom = 1.f;
    };

    struct DisplayInfo
    {
        // Its name, which tells it apart from run to run.
        std::string Name;
        // From 1, in the system's order.
        std::uint32_t Number = 0;
        bool Primary = false;
        // Its desktop's size in pixels, and its refresh rate in hertz, 0 where unknown.
        PixelSize Desktop;
        float RefreshRate = 0.f;
        // The sizes it shows fullscreen at, in pixels, the smallest first.
        std::vector<PixelSize> Modes;
    };

    enum class WindowMode : std::uint8_t
    {
        // The display switched to the window's size.
        Fullscreen,
        // The window covering the display at its desktop's size.
        Borderless,
        Windowed
    };

    // Where and how the window shows.
    struct WindowPlacement
    {
        // The display's name; the primary display where none has it.
        std::string Display;
        WindowMode Mode = WindowMode::Borderless;
        // Fullscreen, the display's mode, the desktop's where zero; windowed, the drawable
        // area's size, kept as it is where zero. Borderless takes the desktop's.
        PixelSize Size;
    };

    // The mouse's motion and wheel, gathered since they were last taken.
    struct PointerMotion
    {
        // In the device's counts, right and down positive.
        float X = 0.f;
        float Y = 0.f;
        // Notches, away from the user positive.
        std::int32_t Wheel = 0;
    };

    // Where the pointer is, from 0 to 1 across the picture shown in the window and down it,
    // beyond those over the bars beside it.
    struct PointerPlace
    {
        float X = 0.f;
        float Y = 0.f;
    };

    // A kind of file a file dialog offers: its name, and its extensions, without dots,
    // separated by semicolons, as "bmod;bpack".
    struct FileKind
    {
        std::string Name;
        std::string Extensions;
    };

    // The window bRunner shows the title in, and the event loop that serves it. SDL3
    // underneath; nothing outside the platform layer sees SDL.
    //
    // Created, run and destroyed on the main thread. GetPixelSize, stop and the keyboard and
    // mouse's state may be called from any thread, such as the title's.
    class RUNNER_API Window
    {
    public:
        // Fails with nullptr where there is no display to open a window on.
        static std::unique_ptr<Window> Create(std::string_view title, PixelSize size);

        ~Window();
        Window(const Window&) = delete;
        Window& operator=(const Window&) = delete;

        // The instance extensions a Vulkan surface for the window needs.
        std::vector<const char*> GetVulkanInstanceExtensions() const;
        // A surface for the window on instance, or VK_NULL_HANDLE. The caller destroys it.
        VkSurfaceKHR CreateVulkanSurface(VkInstance instance) const;
        // Whether the system has a surface for the window to show it on: on Android, not
        // while the app is in the background, which takes it away, losing the Vulkan surface
        // made on it; elsewhere, always. Thread-safe.
        bool HasSurface() const noexcept;

        // Shows title in the window's title bar. On the main thread.
        void SetTitle(std::string_view title);

        // The size of the window's drawable area, zero while minimized.
        PixelSize GetPixelSize() const noexcept;

        // The displays, as the system last reported them. From any thread.
        std::vector<DisplayInfo> GetDisplays() const;

        // The refresh rate of the display the window is on, in hertz; 0 where unknown. From
        // any thread.
        float GetRefreshRate() const noexcept
        {
            return refreshRate.load(std::memory_order_relaxed);
        }

        // The HDR of the display the window is on. From any thread.
        WindowHDR GetHDR() const;

        // Places the window as layout says, on the main thread soon after. From any
        // thread.
        void Place(WindowPlacement layout);

        // Whether the window has the keyboard's focus and is not minimized, or has not had
        // the focus yet. From any thread.
        bool IsFocused() const noexcept
        {
            return focused.load(std::memory_order_relaxed);
        }

        // Whether the key is held, by its USB HID keyboard usage. None is held while the window
        // does not have the focus.
        bool IsKeyHeld(std::uint32_t usage) const noexcept;

        // The character the key at usage types on the system's keyboard layout, unshifted,
        // or 0 for one that types none.
        char32_t KeyCharacter(std::uint32_t usage) const noexcept
        {
            return usage < KeyCount ? keyCharacters[usage].load(std::memory_order_relaxed) : 0;
        }

        // The mouse buttons held: bit 0 the left, then the middle, the right, back and forward.
        std::uint32_t GetMouseButtons() const noexcept
        {
            return mouseButtons.load(std::memory_order_relaxed);
        }

        // The mouse's motion since this was last called.
        PointerMotion TakeMotion() noexcept;

        // Hides the pointer and holds it in the window, which reports its motion still,
        // while the window has the focus.
        void SetMouseCaptured(bool captured) noexcept;

        // The width over the height the picture is shown at, fitted inside the window and
        // centred, as the renderer shows it; zero fills the window. From any thread.
        void SetPictureAspect(float aspect) noexcept
        {
            pictureAspect.store(aspect, std::memory_order_relaxed);
        }

        // Where the pointer is over the picture, while it is over the window.
        std::optional<PointerPlace> GetPointer() const noexcept;

        // Whether the pointer shows over the window, while it is not captured.
        void SetCursorShown(bool shown) noexcept;

        // Shows the pointer as the PNG image at path, hot spot at its top left, scaled so that
        // the larger side of its opaque part spans height of the picture's height; or as the
        // system's own, with an empty path. False where the image could not be read.
        bool SetCursorImage(std::string_view path, float height);

        // While on, what the keys type is gathered, as the system's input method makes it,
        // with Backspace as U'\b' and Enter as U'\r', each as it repeats.
        void SetTextInput(bool on) noexcept;

        // The next character typed, oldest first.
        std::optional<char32_t> TakeText() noexcept;

        // Shows the system's dialog for choosing a file to open, over the window, titled
        // title, listing the files of kinds. chosen is called once, on any thread, with the
        // file chosen, or an empty path where the user chose none or no dialog could show.
        // False, chosen left uncalled, where a dialog is showing already. From any thread.
        bool ChooseFile(std::string title, std::vector<FileKind> kinds, std::function<void(std::filesystem::path)> chosen);

        // Handles the window's events until stop is called or the user closes the window.
        // Returns true when the user closed it.
        bool Run();
        // Makes run return.
        void Stop();

    private:
        // USB HID keyboard usages, as SDL's scancodes are.
        static constexpr std::uint32_t KeyCount = 512;

        Window(SDL_Window* sdlWindow, std::uint32_t events) noexcept;
        void UpdatePixelSize() noexcept;
        void UpdateFocus() noexcept;
        // Reads the displays and the window's one's refresh rate. On the main thread.
        void UpdateDisplays();
        void UpdateRefreshRate() noexcept;
        void UpdateHDR();
        // Places the window as last asked. On the main thread.
        void ApplyPlacement();
        // Shows the file dialog asked for, if any. On the main thread.
        void ApplyFileDialog();
        void SetKey(std::uint32_t usage, bool held) noexcept;
        // Reads what each key types on the layout. On the main thread.
        void UpdateKeyCharacters() noexcept;
        // Lets go of every key and button, and forgets the mouse's motion.
        void Release() noexcept;
        // Captures the mouse, shows the cursor and takes text as asked, while focused. On the
        // main thread.
        void ApplyPointer() noexcept;
        // Asks the main thread to apply what changed.
        void RequestApply() noexcept;
        void UpdatePointer(float x, float y) noexcept;
        void PushText(const char* typed);
        // What an editing key types while text is gathered, as the system's own text
        // events do not: Backspace and Enter.
        void PushEditingKey(std::uint32_t usage);
        void PushCharacter(char32_t character);
        // Makes the cursor for the picture's height, where its image or that changed. On the
        // main thread.
        void ApplyCursor() noexcept;
        // The picture's height in pixels, inside a window of size.
        std::uint32_t PictureHeight(PixelSize size) const noexcept;

        // The most characters kept untaken.
        static constexpr std::size_t TextCapacity = 64;

        SDL_Window* window;
        // The event stop sends, and the one that applies the pointer's and the text's state.
        std::uint32_t stopEvent;
        std::uint32_t applyEvent;
        std::atomic<std::uint64_t> pixelSize{ 0 };
        std::atomic<bool> focused{ true };
        std::array<std::atomic<std::uint64_t>, KeyCount / 64> keys{};
        std::array<std::atomic<char32_t>, KeyCount> keyCharacters{};
        std::atomic<std::uint32_t> mouseButtons{ 0 };
        std::atomic<float> motionX{ 0.f };
        std::atomic<float> motionY{ 0.f };
        std::atomic<std::int32_t> wheel{ 0 };
        std::atomic<bool> mouseCaptured{ false };
        std::atomic<bool> cursorShown{ true };
        std::atomic<bool> textInput{ false };
        // Where the pointer is, and whether it is over the window.
        std::atomic<float> pointerX{ 0.f };
        std::atomic<float> pointerY{ 0.f };
        std::atomic<bool> pointerInside{ false };
        std::mutex textMutex;
        std::deque<char32_t> text;
        std::atomic<float> pictureAspect{ 0.f };

        // The displays, and the placement asked for and not yet made.
        mutable std::mutex displayMutex;
        std::vector<DisplayInfo> displays;
        std::optional<WindowPlacement> placement;
        // A file dialog asked for, which the main thread shows; and whether one is showing,
        // which the dialog's own callback clears, after the window may have gone.
        struct FileDialog;
        std::unique_ptr<FileDialog> fileDialog;
        std::shared_ptr<std::atomic<bool>> choosingFile = std::make_shared<std::atomic<bool>>(false);
        WindowHDR hdr;
        std::atomic<float> refreshRate{ 0.f };

        // The cursor's image, premultiplied, its opaque part's larger side and its share of
        // the picture's height; and whether it changed since it was made into a cursor.
        std::mutex cursorMutex;
        SDL_Surface* cursorImage = nullptr;
        std::uint32_t cursorExtent = 0;
        float cursorHeight = 0.f;
        bool cursorChanged = false;
        // On the main thread: the cursor made, and the picture height it was made for.
        SDL_Cursor* cursor = nullptr;
        std::uint32_t cursorPictureHeight = 0;
        bool hadFocus = false;
    };
}
