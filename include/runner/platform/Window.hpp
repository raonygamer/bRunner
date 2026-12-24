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
    /// Drawable or display mode dimensions in physical pixels.
    struct PixelSize
    {
        std::uint32_t Width = 0;  ///< Horizontal pixel count.
        std::uint32_t Height = 0; ///< Vertical pixel count.

        /// Orders sizes by width and then by height.
        ///
        /// @return Relative order of the two sizes, equal if both dimensions match.
        friend auto operator<=>(const PixelSize&, const PixelSize&) = default;
    };

    /// Brightness range reported by the system for the window's current display.
    struct WindowHDR
    {
        bool Enabled = false; ///< Whether output can exceed SDR white.
        float SDRWhite = 1.f; ///< SDR white in units of 80 nits, defaulting to one if unknown.
        float Headroom = 1.f; ///< Peak brightness relative to SDR white, one without HDR.
    };

    /// Desktop and fullscreen capabilities of one connected display.
    struct DisplayInfo
    {
        std::string Name;             ///< System name for matching a display across runs, or its number as text if unnamed.
        std::uint32_t Number = 0;     ///< One-based position in the system's current enumeration.
        bool Primary = false;         ///< Whether this display is the default destination for placement.
        PixelSize Desktop;            ///< Desktop size in pixels, zero if unavailable.
        float RefreshRate = 0.f;      ///< Desktop refresh rate in hertz, zero if unknown.
        std::vector<PixelSize> Modes; ///< Distinct supported fullscreen sizes, ordered by width then height.
    };

    /// How the window occupies the chosen display.
    enum class WindowMode : std::uint8_t
    {
        Fullscreen, ///< Switches the display to the requested mode.
        Borderless, ///< Covers the display at its current desktop size.
        Windowed    ///< Centres a resizable window on the selected display.
    };

    /// Requested display, presentation mode and drawable dimensions.
    struct WindowPlacement
    {
        std::string Display; ///< Display name to match, falling back to the primary display.
        /// Whether to switch display modes, cover the desktop or show a movable window.
        WindowMode Mode = WindowMode::Borderless;
        /// Fullscreen resolution or windowed drawable size. A zero dimension selects the desktop mode in
        /// fullscreen or keeps the current window size. Borderless ignores this field.
        PixelSize Size;
    };

    /// Mouse travel and wheel movement accumulated since the last read.
    struct PointerMotion
    {
        float X = 0.f;          ///< Horizontal device counts, positive to the right.
        float Y = 0.f;          ///< Vertical device counts, positive downwards.
        std::int32_t Wheel = 0; ///< Wheel notches, positive away from the user.
    };

    /// Pointer coordinates relative to the displayed picture, extending outside [0, 1] over the bars.
    struct PointerPlace
    {
        float X = 0.f; ///< Horizontal position from the left edge (0) to the right (1).
        float Y = 0.f; ///< Vertical position from the top edge (0) to the bottom (1).
    };

    /// Named filter offered by the file chooser.
    struct FileKind
    {
        std::string Name;       ///< Label shown in the dialog.
        std::string Extensions; ///< Semicolon-separated file extensions without leading dots.
    };

    /// Main-thread input and refresh events for a host panel independent of title frames.
    struct PanelEvent
    {
        /// Events a panel may handle before the game sees them.
        enum class Kind
        {
            Refresh, ///< Time to update the panel even when the title is idle.
            Key,     ///< Key press, in USB keyboard usages.
            Click,   ///< Primary pointer press.
            Wheel,   ///< Vertical scroll.
            Release  ///< End a primary pointer drag.
        };

        Kind Type = Kind::Refresh; ///< Which fields apply.
        std::uint32_t Key = 0;     ///< Physical key for a press.
        bool Shift = false;        ///< Shift held at key down.
        std::int32_t Scroll = 0;   ///< Signed wheel notches.
        PointerPlace Pointer;      ///< Fraction of the whole window, including any letterbox.
    };

    /// Owns the title window and the main event loop, keeping SDL inside the platform layer.
    ///
    /// @note Create, run and destroy the window on the main thread. Input and display snapshots and Stop() are
    ///       available from any thread.
    class RUNNER_API Window
    {
    public:
        /// Opens a resizable high-density window and initializes display and key information.
        ///
        /// @param title Initial title bar text.
        /// @param size Initial dimensions in window coordinates before pixel density scaling.
        /// @return The new window, or null if video initialization, event registration or window creation fails.
        /// @note BLACK uses a landscape picture. Its 640 by 480 viewport and widescreen view both have greater
        ///       width than height, so mobile displays can use either landscape orientation.
        static std::unique_ptr<Window> Create(std::string_view title, PixelSize size);

        /// Releases the custom cursor, window and video subsystem on the main thread.
        ~Window();
        /// Prevents copying ownership of the native window.
        Window(const Window&) = delete;
        /// Keeps the event loop bound to the window it opened.
        Window& operator=(const Window&) = delete;

        /// Queries the instance requirements for creating a presentation surface.
        ///
        /// @return Borrowed extension names supplied by SDL, or an empty list if unavailable.
        std::vector<const char*> GetVulkanInstanceExtensions() const;
        /// Creates a presentation surface for this window.
        ///
        /// @param instance Vulkan instance with the required window extensions enabled.
        /// @return The new surface or VK_NULL_HANDLE on failure.
        /// @note The caller must destroy the surface before releasing the instance.
        VkSurfaceKHR CreateVulkanSurface(VkInstance instance) const;
        /// Tests whether the system has a native surface for the window.
        ///
        /// @return False while Android has withdrawn the surface in the background, true on other platforms.
        /// @note Callable from any thread. On Android, losing the native surface also invalidates the Vulkan
        ///       surface.
        bool HasSurface() const noexcept;

        /// @return A stable identifier for this foreground session, or zero while suspended.
        /// @note A pause and resume can both occur between two presentation calls.
        std::uint32_t GetSurfaceGeneration() const noexcept
        {
            const auto value = surfaceGeneration.load(std::memory_order_acquire);
            return (value & 1u) ? value : 0;
        }

        /// Updates the title bar on the main thread.
        ///
        /// @param title Replacement title bar text.
        void SetTitle(std::string_view title);

        /// Reads both drawable dimensions in one snapshot.
        ///
        /// @return Size in physical pixels, zero when minimized.
        PixelSize GetPixelSize() const noexcept;

        /// Copies the latest display enumeration for use on any thread.
        ///
        /// @return Connected displays in system order, empty when none were reported.
        std::vector<DisplayInfo> GetDisplays() const;

        /// Reads the current mode of the display containing the window.
        ///
        /// @return Refresh rate in hertz, zero if unknown.
        float GetRefreshRate() const noexcept
        {
            return refreshRate.load(std::memory_order_relaxed);
        }

        /// Reads the current display's HDR properties.
        ///
        /// @return Latest brightness range with SDR defaults for missing properties.
        WindowHDR GetHDR() const;

        /// Requests a move or mode change on the main thread.
        ///
        /// @param layout Desired display, mode and size.
        /// @note Any thread may request a placement. A later request supersedes an unapplied one.
        void Place(WindowPlacement layout);

        /// Reports keyboard focus, allowing the first frame before the compositor assigns focus.
        ///
        /// @return True before the first focus event or when focused and unminimized.
        bool IsFocused() const noexcept
        {
            return focused.load(std::memory_order_relaxed);
        }

        /// Tests a physical key regardless of keyboard layout.
        ///
        /// @param usage USB HID keyboard usage corresponding to the physical key.
        /// @return True if pressed. Out-of-range keys read as released, and losing focus clears all keys.
        bool IsKeyHeld(std::uint32_t usage) const noexcept;

        /// Looks up a physical key in the current system layout.
        ///
        /// @param usage USB HID keyboard usage corresponding to the physical key.
        /// @return Unshifted Unicode character, or zero for an invalid or nonprinting key.
        char32_t KeyCharacter(std::uint32_t usage) const noexcept
        {
            return usage < KeyCount ? keyCharacters[usage].load(std::memory_order_relaxed) : 0;
        }

        /// Samples the held mouse buttons.
        ///
        /// @return Bits zero through four for left, middle, right, back and forward respectively.
        std::uint32_t GetMouseButtons() const noexcept
        {
            return mouseButtons.load(std::memory_order_relaxed);
        }

        /// Consumes the accumulated pointer movement.
        ///
        /// @return Relative counts and wheel notches since the previous read or input reset.
        PointerMotion TakeMotion() noexcept;

        /// Requests relative motion with the pointer hidden and confined while focused.
        ///
        /// @param captured True to capture motion, false to free the pointer.
        void SetMouseCaptured(bool captured) noexcept;

        /// Matches pointer coordinates and cursor scaling to the renderer's centred picture.
        ///
        /// @param aspect Width divided by height, or zero to use the full window.
        void SetPictureAspect(float aspect) noexcept
        {
            pictureAspect.store(aspect, std::memory_order_relaxed);
        }

        /// Maps the current pointer into the fitted picture.
        ///
        /// @return Position including any surrounding bars, or no value outside the window.
        std::optional<PointerPlace> GetPointer() const noexcept;

        /// Requests cursor visibility over the window when capture is inactive.
        ///
        /// @param shown True to show the free cursor.
        void SetCursorShown(bool shown) noexcept;

        /// Loads a PNG cursor for the main thread to scale, with the hot spot at its top left.
        ///
        /// @param path PNG filename or an empty string to restore the system cursor.
        /// @param height Desired longer side of the visible cursor as a fraction of picture height.
        /// @return False if the image cannot be read or converted. True queues a change, with the system cursor
        ///         as fallback if creation fails.
        bool SetCursorImage(std::string_view path, float height);

        /// Enables or disables text entry through the system input method, clearing queued text on a change.
        ///
        /// Backspace and Enter contribute backspace and carriage return characters, including repeats.
        ///
        /// @param on True to start gathering text, false to stop.
        void SetTextInput(bool on) noexcept;

        /// Consumes one character of committed text.
        ///
        /// @return The oldest pending Unicode code point or no value when the queue is empty.
        std::optional<char32_t> TakeText() noexcept;

        /// Queues the system dialog for opening a single file.
        ///
        /// @param title Caption of the native file chooser.
        /// @param kinds Named extension filters to offer.
        /// @param chosen Called once on completion with the chosen path, or an empty path for cancellation or
        ///        dialog failure.
        /// @return True if queued. False if another dialog is pending or visible, in which case @p chosen is
        ///         never called.
        /// @note Any thread may request the dialog. The callback can run on any thread and may outlive the
        ///       window.
        bool ChooseFile(std::string title, std::vector<FileKind> kinds, std::function<void(std::filesystem::path)> chosen);

        /// Dispatches window and input events on the main thread.
        ///
        /// @return True on a close or quit request, false on Stop() or a failed event wait.
        bool Run();

        /// Registers an independent panel. Returning true consumes a press.
        ///
        /// @param handler Main-thread callback, empty to unregister.
        /// @note Set before Run and clear after it returns. Never call the title from the callback.
        void SetPanelHandler(std::function<bool(const PanelEvent&)> handler);
        /// Switches pointer ownership between the title and the panel on the main thread.
        ///
        /// @param active Whether to release mouse capture and suppress input to the title.
        void SetPanelActive(bool active);
        /// Posts a request from any thread for Run() to return.
        void Stop();

    private:
        /// Number of USB HID keyboard usage slots indexed by SDL scancode.
        static constexpr std::uint32_t KeyCount = 512;

        /// Takes ownership of the native window and the events reserved for its loop.
        ///
        /// @param sdlWindow Newly opened SDL window.
        /// @param events First of two consecutive event identifiers reserved for Stop() and RequestApply().
        Window(SDL_Window* sdlWindow, std::uint32_t events) noexcept;
        /// Publishes the drawable dimensions together, using zero while minimized.
        void UpdatePixelSize() noexcept;
        /// Refreshes focus, clears stale input and reconciles capture and text entry.
        void UpdateFocus() noexcept;
        /// Rebuilds the display list and refreshes the current rate and HDR data on the main thread.
        void UpdateDisplays();
        /// Publishes the window display's current refresh rate or zero if unavailable.
        void UpdateRefreshRate() noexcept;
        /// Caches brightness properties from the native window with SDR defaults.
        void UpdateHDR();
        /// Consumes the latest placement on the main thread, falling back to borderless if fullscreen fails.
        void ApplyPlacement();
        /// Opens a pending chooser on the main thread and hands its storage to the completion callback.
        void ApplyFileDialog();
        /// Updates the bit for a key press or release, ignoring unsupported usages.
        ///
        /// @param usage USB HID keyboard usage corresponding to the physical key.
        /// @param held True on press, false on release.
        void SetKey(std::uint32_t usage, bool held) noexcept;
        /// Rebuilds the unshifted layout table on the main thread.
        void UpdateKeyCharacters() noexcept;
        /// Clears all held keys and buttons and discards accumulated motion.
        void Release() noexcept;
        /// Applies cursor requests on the main thread and gates capture and text input on focus.
        void ApplyPointer() noexcept;
        /// Wakes the event loop to apply pointer, text, placement and file dialog requests.
        void RequestApply() noexcept;
        /// Normalizes a pointer event by the logical window size and marks the pointer as inside.
        ///
        /// @param x Horizontal position in window points from the left.
        /// @param y Vertical position in window points from the top.
        void UpdatePointer(float x, float y) noexcept;
        /// Decodes committed UTF-8 into the queue while text input is enabled.
        ///
        /// @param typed Null-terminated UTF-8 from the input method, ignored if null.
        void PushText(const char* typed);
        /// Handles an explicit paste shortcut on the window thread. Never poll the clipboard.
        void PasteText();
        /// Queues Backspace or Enter while typing, since the input method omits these keys.
        ///
        /// @param usage USB HID keyboard usage corresponding to the physical key.
        void PushEditingKey(std::uint32_t usage);
        /// Appends one code point, discarding it if the queue is already full.
        ///
        /// @param character Unicode code point to append.
        void PushCharacter(char32_t character);
        /// Rebuilds the main thread's cursor when the source image or fitted picture height changes.
        void ApplyCursor() noexcept;
        /// Fits the requested picture aspect inside a drawable area.
        ///
        /// @param size Drawable dimensions in pixels.
        /// @return Picture height in pixels after excluding any horizontal bars.
        std::uint32_t PictureHeight(PixelSize size) const noexcept;

        static constexpr std::size_t TextCapacity = 64; ///< Maximum number of unread code points retained.

        std::function<bool(const PanelEvent&)> panelHandler; ///< Host commands polled independently of guest frames.
        bool panelActive = false;                            ///< The host panel owns the pointer and keyboard while visible.
        SDL_Window* window;                                  ///< Owned native window served by Run().
        std::uint32_t stopEvent;                             ///< Private event that ends the main loop.
        std::uint32_t applyEvent;                            ///< Private event that dispatches pending requests on the main thread.
        /// Drawable width in the upper 32 bits and height in the lower 32 bits.
        std::atomic<std::uint64_t> pixelSize{ 0 };
        std::atomic<bool> focused{ true }; ///< Effective focus including the initial grace period before first focus.
        /// Held-key bits indexed by USB HID usage.
        std::array<std::atomic<std::uint64_t>, KeyCount / 64> keys{};
        /// Unshifted character for each usage in the latest layout.
        std::array<std::atomic<char32_t>, KeyCount> keyCharacters{};
        std::atomic<std::uint32_t> mouseButtons{ 0 }; ///< Held mouse button bits in SDL order.
        std::atomic<float> motionX{ 0.f };            ///< Horizontal counts pending consumption.
        std::atomic<float> motionY{ 0.f };            ///< Vertical counts pending consumption.
        std::atomic<std::int32_t> wheel{ 0 };         ///< Signed wheel notches pending consumption.
        std::atomic<bool> mouseCaptured{ false };     ///< Requested relative mouse mode, suspended when unfocused.
        std::atomic<bool> cursorShown{ true };        ///< Visibility requested when the mouse is free.
        std::atomic<bool> textInput{ false };         ///< Whether to collect committed characters and editing keys.
        std::atomic<float> pointerX{ 0.f };           ///< Last horizontal position as a fraction of window width.
        std::atomic<float> pointerY{ 0.f };           ///< Last vertical position as a fraction of window height.
        std::atomic<bool> pointerInside{ false };     ///< Whether the last pointer position belongs to this window.
        std::mutex textMutex;                         ///< Serializes character arrival, consumption and resets.
        std::deque<char32_t> text;                    ///< Unread Unicode code points with the oldest at the front.
        std::atomic<float> pictureAspect{ 0.f };      ///< Fitted width divided by height, zero to fill the window.

        /// Protects display and HDR snapshots and pending placement and dialog requests.
        mutable std::mutex displayMutex;
        std::vector<DisplayInfo> displays;        ///< Latest system enumeration with supported sizes.
        std::optional<WindowPlacement> placement; ///< Most recent request waiting for the main thread.
        /// Storage shared with the native dialog until its callback completes.
        struct FileDialog;
        std::unique_ptr<FileDialog> fileDialog; ///< Pending request until ownership passes to the dialog callback.
        /// Shared busy flag that the callback can clear after window destruction.
        std::shared_ptr<std::atomic<bool>> choosingFile = std::make_shared<std::atomic<bool>>(false);
        WindowHDR hdr;                         ///< Latest HDR properties for the display hosting this window.
        std::atomic<float> refreshRate{ 0.f }; ///< Current display refresh rate in hertz, zero if unavailable.

        std::mutex cursorMutex;                ///< Protects the source image and sizing data during cursor replacement.
        SDL_Surface* cursorImage = nullptr;    ///< Owned premultiplied image for scaling, null for the system cursor.
        std::uint32_t cursorExtent = 0;        ///< Longer visible side in pixels, falling back to the full image extent.
        float cursorHeight = 0.f;              ///< Requested visible size as a fraction of the picture height.
        bool cursorChanged = false;            ///< Whether the source has changed since the last cursor rebuild.
        SDL_Cursor* cursor = nullptr;          ///< Custom cursor owned by the main thread, null for the system cursor.
        std::uint32_t cursorPictureHeight = 0; ///< Fitted picture height used for the last cursor build.
        bool hadFocus = false;                 ///< Whether the window has ever received real keyboard focus.

        std::atomic<std::uint32_t> surfaceGeneration{ 1 }; ///< Odd while foregrounded, even while suspended.
    };
}
