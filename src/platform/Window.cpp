#include <runner/platform/Window.hpp>

#include "Log.hpp"
#include "platform/SDLSession.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>
#include <utility>

namespace runner::platform
{
    // Whole before the constructor, whose unwinding destroys the window's pointer to it.
    struct Window::FileDialog
    {
        std::string Title;
        std::vector<FileKind> Kinds;
        std::vector<SDL_DialogFileFilter> Filters;
        std::function<void(std::filesystem::path)> Chosen;
        std::shared_ptr<std::atomic<bool>> Showing;
    };

    std::unique_ptr<Window> Window::create(std::string_view title, PixelSize size)
    {
        if (!SDL_InitSubSystem(SDL_INIT_VIDEO))
        {
            logLine("platform: display unavailable: {}", SDL_GetError());
            return nullptr;
        }
        // Stopping, and applying the pointer's and the text's state.
        const std::uint32_t events = SDL_RegisterEvents(2);
#ifdef SDL_PLATFORM_ANDROID
        // SDL's Android wait pumps events and queues a poll sentinel on each turn, and every
        // queued event wakes the wait again, so SDL_WaitEvent spun a core. The sentinel only
        // ends SDL_PollEvent's rounds, which bRunner does not use.
        SDL_SetEventEnabled(SDL_EVENT_POLL_SENTINEL, false);
#endif
        const std::string name(title);
        // The game is landscape only: on phones, either way round, whatever the user's
        // rotation lock holds; desktops ignore it.
        SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
        SDL_Window* window = SDL_CreateWindow(name.c_str(), static_cast<int>(size.Width), static_cast<int>(size.Height), SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
        if (!window || events == 0)
        {
            logLine("platform: window creation failed: {}", SDL_GetError());
            if (window)
            {
                SDL_DestroyWindow(window);
            }
            quitSubsystem(SDL_INIT_VIDEO);
            return nullptr;
        }
        std::unique_ptr<Window> result(new Window(window, events));
        result->updatePixelSize();
        result->updateKeyCharacters();
        result->updateDisplays();
        return result;
    }

    Window::Window(SDL_Window* window, std::uint32_t events) noexcept :
        m_Window(window),
        m_StopEvent(events),
        m_ApplyEvent(events + 1)
    {
    }

    Window::~Window()
    {
        if (m_Cursor)
        {
            SDL_SetCursor(SDL_GetDefaultCursor());
            SDL_DestroyCursor(m_Cursor);
        }
        SDL_DestroySurface(m_CursorImage);
        SDL_DestroyWindow(m_Window);
        quitSubsystem(SDL_INIT_VIDEO);
    }

    void Window::setTitle(std::string_view title)
    {
        const std::string text(title);
        SDL_SetWindowTitle(m_Window, text.c_str());
    }

    std::vector<const char*> Window::vulkanInstanceExtensions() const
    {
        Uint32 count = 0;
        const char* const* names = SDL_Vulkan_GetInstanceExtensions(&count);
        if (!names)
        {
            return {};
        }
        return { names, names + count };
    }

    VkSurfaceKHR Window::createVulkanSurface(VkInstance instance) const
    {
        VkSurfaceKHR surface = VK_NULL_HANDLE;
        if (!SDL_Vulkan_CreateSurface(m_Window, instance, nullptr, &surface))
        {
            logLine("platform: Vulkan surface creation failed: {}", SDL_GetError());
            return VK_NULL_HANDLE;
        }
        return surface;
    }

    bool Window::hasSurface() const noexcept
    {
#ifdef __ANDROID__
        return SDL_GetPointerProperty(SDL_GetWindowProperties(m_Window), SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER, nullptr) != nullptr;
#else
        return true;
#endif
    }

    PixelSize Window::pixelSize() const noexcept
    {
        const std::uint64_t packed = m_PixelSize.load(std::memory_order_relaxed);
        return { static_cast<std::uint32_t>(packed >> 32), static_cast<std::uint32_t>(packed) };
    }

    void Window::updatePixelSize() noexcept
    {
        int width = 0;
        int height = 0;
        if ((SDL_GetWindowFlags(m_Window) & SDL_WINDOW_MINIMIZED) == 0)
        {
            SDL_GetWindowSizeInPixels(m_Window, &width, &height);
        }
        m_PixelSize.store(std::uint64_t(static_cast<std::uint32_t>(width)) << 32 | static_cast<std::uint32_t>(height), std::memory_order_relaxed);
    }

    namespace
    {
        // The smallest size the display list offers, as the console's own.
        constexpr std::uint32_t LeastModeWidth = 640;

        PixelSize pixels(const SDL_DisplayMode& mode) noexcept
        {
            const float density = mode.pixel_density > 0.f ? mode.pixel_density : 1.f;
            return { static_cast<std::uint32_t>(std::lround(static_cast<float>(mode.w) * density)), static_cast<std::uint32_t>(std::lround(static_cast<float>(mode.h) * density)) };
        }
    }

    std::vector<DisplayInfo> Window::displays() const
    {
        const std::lock_guard lock(m_DisplayMutex);
        return m_Displays;
    }

    void Window::updateDisplays()
    {
        std::vector<DisplayInfo> displays;
        int count = 0;
        SDL_DisplayID* const ids = SDL_GetDisplays(&count);
        const SDL_DisplayID primary = SDL_GetPrimaryDisplay();
        for (int index = 0; ids && index < count; index++)
        {
            DisplayInfo display;
            const char* const name = SDL_GetDisplayName(ids[index]);
            display.Name = name ? name : std::to_string(index + 1);
            display.Number = static_cast<std::uint32_t>(index + 1);
            display.Primary = ids[index] == primary;
            if (const SDL_DisplayMode* const desktop = SDL_GetDesktopDisplayMode(ids[index]))
            {
                display.Desktop = pixels(*desktop);
                display.RefreshRate = desktop->refresh_rate;
            }
            int modeCount = 0;
            if (SDL_DisplayMode** const modes = SDL_GetFullscreenDisplayModes(ids[index], &modeCount))
            {
                for (int mode = 0; mode < modeCount; mode++)
                {
                    const PixelSize size = pixels(*modes[mode]);
                    if (size.Width >= LeastModeWidth)
                    {
                        display.Modes.push_back(size);
                    }
                }
                SDL_free(modes);
            }
            std::ranges::sort(display.Modes);
            const auto duplicates = std::ranges::unique(display.Modes);
            display.Modes.erase(duplicates.begin(), duplicates.end());
            displays.push_back(std::move(display));
        }
        SDL_free(ids);
        {
            const std::lock_guard lock(m_DisplayMutex);
            m_Displays = std::move(displays);
        }
        updateRefreshRate();
        updateHDR();
    }

    void Window::updateHDR()
    {
        const SDL_PropertiesID properties = SDL_GetWindowProperties(m_Window);
        WindowHDR hdr;
        hdr.Enabled = SDL_GetBooleanProperty(properties, SDL_PROP_WINDOW_HDR_ENABLED_BOOLEAN, false);
        hdr.SDRWhite = SDL_GetFloatProperty(properties, SDL_PROP_WINDOW_SDR_WHITE_LEVEL_FLOAT, 1.f);
        hdr.Headroom = SDL_GetFloatProperty(properties, SDL_PROP_WINDOW_HDR_HEADROOM_FLOAT, 1.f);
        const std::lock_guard lock(m_DisplayMutex);
        m_HDR = hdr;
    }

    WindowHDR Window::hdr() const
    {
        const std::lock_guard lock(m_DisplayMutex);
        return m_HDR;
    }

    void Window::updateRefreshRate() noexcept
    {
        const SDL_DisplayMode* const mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(m_Window));
        m_RefreshRate.store(mode ? mode->refresh_rate : 0.f, std::memory_order_relaxed);
    }

    void Window::place(WindowPlacement placement)
    {
        {
            const std::lock_guard lock(m_DisplayMutex);
            m_Placement = std::move(placement);
        }
        requestApply();
    }

    void Window::applyPlacement()
    {
        std::optional<WindowPlacement> placement;
        {
            const std::lock_guard lock(m_DisplayMutex);
            placement = std::exchange(m_Placement, std::nullopt);
        }
        if (!placement)
        {
            return;
        }
        int count = 0;
        SDL_DisplayID* const ids = SDL_GetDisplays(&count);
        SDL_DisplayID display = SDL_GetPrimaryDisplay();
        for (int index = 0; ids && index < count; index++)
        {
            const char* const name = SDL_GetDisplayName(ids[index]);
            if (name && placement->Display == name)
            {
                display = ids[index];
                break;
            }
        }
        SDL_free(ids);
        const auto centre = static_cast<int>(SDL_WINDOWPOS_CENTERED_DISPLAY(display));
        WindowMode mode = placement->Mode;
        if (mode == WindowMode::Fullscreen)
        {
            PixelSize size = placement->Size;
            if (size.Width == 0 || size.Height == 0)
            {
                const SDL_DisplayMode* const desktop = SDL_GetDesktopDisplayMode(display);
                size = desktop ? pixels(*desktop) : PixelSize{};
            }
            SDL_DisplayMode chosen{};
            if (size.Width != 0 && SDL_GetClosestFullscreenDisplayMode(display, static_cast<int>(size.Width), static_cast<int>(size.Height), 0.f, true, &chosen) && SDL_SetWindowFullscreenMode(m_Window, &chosen) && SDL_SetWindowFullscreen(m_Window, true))
            {
                logLine("platform: fullscreen {}x{}", size.Width, size.Height);
                return;
            }
            // The desktop's size at least, where the display has no such mode.
            logLine("platform: fullscreen {}x{} failed: {}; using borderless", size.Width, size.Height, SDL_GetError());
            mode = WindowMode::Borderless;
        }
        if (mode == WindowMode::Borderless)
        {
            // Fullscreen on the display the window is on.
            SDL_SetWindowFullscreen(m_Window, false);
            SDL_SetWindowPosition(m_Window, centre, centre);
            if (!SDL_SetWindowFullscreenMode(m_Window, nullptr) || !SDL_SetWindowFullscreen(m_Window, true))
            {
                logLine("platform: borderless failed: {}", SDL_GetError());
            }
            return;
        }
        SDL_SetWindowFullscreen(m_Window, false);
        if (placement->Size.Width != 0 && placement->Size.Height != 0)
        {
            // The size asked for is the drawable area's, in pixels.
            const float density = SDL_GetWindowPixelDensity(m_Window) > 0.f ? SDL_GetWindowPixelDensity(m_Window) : 1.f;
            SDL_SetWindowSize(m_Window, static_cast<int>(std::lround(static_cast<float>(placement->Size.Width) / density)), static_cast<int>(std::lround(static_cast<float>(placement->Size.Height) / density)));
        }
        SDL_SetWindowPosition(m_Window, centre, centre);
    }

    void Window::updateFocus() noexcept
    {
        const bool focused = (SDL_GetWindowFlags(m_Window) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_INPUT_FOCUS)) == SDL_WINDOW_INPUT_FOCUS;
        // Until it first has the focus, the window counts as focused: a compositor may show
        // it, and so give it the focus, only once a frame is presented into it.
        m_HadFocus = m_HadFocus || focused;
        m_Focused.store(focused || !m_HadFocus, std::memory_order_relaxed);
        if (!focused)
        {
            release();
        }
        applyPointer();
    }

    bool Window::keyHeld(std::uint32_t usage) const noexcept
    {
        return usage < KeyCount && (m_Keys[usage / 64].load(std::memory_order_relaxed) >> usage % 64 & 1) != 0;
    }

    void Window::setKey(std::uint32_t usage, bool held) noexcept
    {
        if (usage >= KeyCount)
        {
            return;
        }
        const std::uint64_t bit = std::uint64_t(1) << usage % 64;
        if (held)
        {
            m_Keys[usage / 64].fetch_or(bit, std::memory_order_relaxed);
        }
        else
        {
            m_Keys[usage / 64].fetch_and(~bit, std::memory_order_relaxed);
        }
    }

    void Window::updateKeyCharacters() noexcept
    {
        for (std::uint32_t usage = 0; usage < KeyCount; usage++)
        {
            const SDL_Keycode key = SDL_GetKeyFromScancode(static_cast<SDL_Scancode>(usage), SDL_KMOD_NONE, false);
            // Keys that type a character are named by it; the others carry SDLK_SCANCODE_MASK.
            const bool typed = (key & SDLK_SCANCODE_MASK) == 0 && key >= 0x20 && key != 0x7F;
            m_KeyCharacters[usage].store(typed ? static_cast<char32_t>(key) : 0, std::memory_order_relaxed);
        }
    }

    PointerMotion Window::takeMotion() noexcept
    {
        return { m_MotionX.exchange(0.f, std::memory_order_relaxed), m_MotionY.exchange(0.f, std::memory_order_relaxed), m_Wheel.exchange(0, std::memory_order_relaxed) };
    }

    void Window::release() noexcept
    {
        for (auto& keys : m_Keys)
        {
            keys.store(0, std::memory_order_relaxed);
        }
        m_MouseButtons.store(0, std::memory_order_relaxed);
        static_cast<void>(takeMotion());
    }

    bool Window::chooseFile(std::string title, std::vector<FileKind> kinds, std::function<void(std::filesystem::path)> chosen)
    {
        if (m_ChoosingFile->exchange(true))
        {
            return false;
        }
        auto dialog = std::make_unique<FileDialog>(FileDialog{ std::move(title), std::move(kinds), {}, std::move(chosen), m_ChoosingFile });
        {
            const std::lock_guard lock(m_DisplayMutex);
            m_FileDialog = std::move(dialog);
        }
        requestApply();
        return true;
    }

    void Window::applyFileDialog()
    {
        std::unique_ptr<FileDialog> dialog;
        {
            const std::lock_guard lock(m_DisplayMutex);
            dialog = std::move(m_FileDialog);
        }
        if (!dialog)
        {
            return;
        }
        // The names and patterns stay with the dialog until its callback.
        for (const FileKind& kind : dialog->Kinds)
        {
            dialog->Filters.push_back({ kind.Name.c_str(), kind.Extensions.c_str() });
        }
        const SDL_PropertiesID properties = SDL_CreateProperties();
        SDL_SetStringProperty(properties, SDL_PROP_FILE_DIALOG_TITLE_STRING, dialog->Title.c_str());
        SDL_SetPointerProperty(properties, SDL_PROP_FILE_DIALOG_WINDOW_POINTER, m_Window);
        SDL_SetPointerProperty(properties, SDL_PROP_FILE_DIALOG_FILTERS_POINTER, dialog->Filters.data());
        SDL_SetNumberProperty(properties, SDL_PROP_FILE_DIALOG_NFILTERS_NUMBER, static_cast<Sint64>(dialog->Filters.size()));
        SDL_SetBooleanProperty(properties, SDL_PROP_FILE_DIALOG_MANY_BOOLEAN, false);
        // The callback owns it from here, and may come at once, on this thread or another.
        SDL_ShowFileDialogWithProperties(
            SDL_FILEDIALOG_OPENFILE, [](void* data, const char* const* files, int)
        {
            const std::unique_ptr<FileDialog> owned(static_cast<FileDialog*>(data));
            std::filesystem::path chosen;
            if (!files)
            {
                logLine("platform: file dialog failed: {}", SDL_GetError());
            }
            else if (files[0])
            {
                const std::string_view text = files[0];
                chosen = std::filesystem::path(std::u8string(text.begin(), text.end()));
            }
            // Cleared first, so that the chooser may ask again from its callback.
            owned->Showing->store(false);
            owned->Chosen(std::move(chosen));
        }, dialog.release(), properties
        );
        SDL_DestroyProperties(properties);
    }

    void Window::requestApply() noexcept
    {
        SDL_Event event{};
        event.type = m_ApplyEvent;
        SDL_PushEvent(&event);
    }

    void Window::setMouseCaptured(bool captured) noexcept
    {
        if (m_MouseCaptured.exchange(captured, std::memory_order_relaxed) != captured)
        {
            requestApply();
        }
    }

    void Window::setCursorShown(bool shown) noexcept
    {
        if (m_CursorShown.exchange(shown, std::memory_order_relaxed) != shown)
        {
            requestApply();
        }
    }

    void Window::setTextInput(bool on) noexcept
    {
        if (m_TextInput.exchange(on, std::memory_order_relaxed) == on)
        {
            return;
        }
        {
            std::scoped_lock lock(m_TextMutex);
            m_Text.clear();
        }
        requestApply();
    }

    std::optional<char32_t> Window::takeText() noexcept
    {
        std::scoped_lock lock(m_TextMutex);
        if (m_Text.empty())
        {
            return std::nullopt;
        }
        const char32_t character = m_Text.front();
        m_Text.pop_front();
        return character;
    }

    void Window::pushText(const char* text)
    {
        if (!m_TextInput.load(std::memory_order_relaxed) || !text)
        {
            return;
        }
        while (*text)
        {
            const Uint32 character = SDL_StepUTF8(&text, nullptr);
            if (character != 0)
            {
                pushCharacter(static_cast<char32_t>(character));
            }
        }
    }

    void Window::pushEditingKey(std::uint32_t usage)
    {
        if (!m_TextInput.load(std::memory_order_relaxed))
        {
            return;
        }
        switch (usage)
        {
        case SDL_SCANCODE_BACKSPACE:
            pushCharacter(U'\b');
            break;
        case SDL_SCANCODE_RETURN:
        case SDL_SCANCODE_KP_ENTER:
            pushCharacter(U'\r');
            break;
        default:
            break;
        }
    }

    void Window::pushCharacter(char32_t character)
    {
        std::scoped_lock lock(m_TextMutex);
        if (m_Text.size() < TextCapacity)
        {
            m_Text.push_back(character);
        }
    }

    std::optional<PointerPlace> Window::pointer() const noexcept
    {
        if (!m_PointerInside.load(std::memory_order_relaxed))
        {
            return std::nullopt;
        }
        PointerPlace place = { m_PointerX.load(std::memory_order_relaxed), m_PointerY.load(std::memory_order_relaxed) };
        const PixelSize size = pixelSize();
        const float aspect = m_PictureAspect.load(std::memory_order_relaxed);
        if (aspect <= 0.f || size.Width == 0 || size.Height == 0)
        {
            return place;
        }
        // As the renderer fits the picture: its full height in a wider window, its full width
        // in a narrower one.
        const float window = static_cast<float>(size.Width) / static_cast<float>(size.Height);
        if (window > aspect)
        {
            place.X = (place.X - 0.5f) * window / aspect + 0.5f;
        }
        else
        {
            place.Y = (place.Y - 0.5f) * aspect / window + 0.5f;
        }
        return place;
    }

    void Window::updatePointer(float x, float y) noexcept
    {
        int width = 0;
        int height = 0;
        if (!SDL_GetWindowSize(m_Window, &width, &height) || width <= 0 || height <= 0)
        {
            return;
        }
        // In the window's points, as SDL reports the pointer.
        m_PointerX.store(x / static_cast<float>(width), std::memory_order_relaxed);
        m_PointerY.store(y / static_cast<float>(height), std::memory_order_relaxed);
        m_PointerInside.store(true, std::memory_order_relaxed);
    }

    std::uint32_t Window::pictureHeight(PixelSize size) const noexcept
    {
        const float aspect = m_PictureAspect.load(std::memory_order_relaxed);
        if (aspect <= 0.f)
        {
            return size.Height;
        }
        return std::min(size.Height, static_cast<std::uint32_t>(static_cast<float>(size.Width) / aspect));
    }

    bool Window::setCursorImage(std::string_view path, float height)
    {
        SDL_Surface* image = nullptr;
        std::uint32_t extent = 0;
        if (!path.empty())
        {
            const std::string file(path);
            SDL_Surface* loaded = SDL_LoadPNG(file.c_str());
            image = loaded ? SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_ARGB8888) : nullptr;
            SDL_DestroySurface(loaded);
            if (!image || !SDL_PremultiplySurfaceAlpha(image, false))
            {
                logLine("platform: cursor {} unreadable: {}", file, SDL_GetError());
                SDL_DestroySurface(image);
                return false;
            }
            // The larger side of what shows: pixels at least an eighth opaque.
            int left = image->w;
            int top = image->h;
            int right = 0;
            int bottom = 0;
            for (int y = 0; y < image->h; y++)
            {
                const auto* row = reinterpret_cast<const std::uint32_t*>(static_cast<const std::uint8_t*>(image->pixels) + static_cast<std::ptrdiff_t>(y) * image->pitch);
                for (int x = 0; x < image->w; x++)
                {
                    if (row[x] >> 24 >= 32)
                    {
                        left = std::min(left, x);
                        top = std::min(top, y);
                        right = std::max(right, x + 1);
                        bottom = std::max(bottom, y + 1);
                    }
                }
            }
            extent = static_cast<std::uint32_t>(right > left ? std::max(right - left, bottom - top) : std::max(image->w, image->h));
        }
        {
            std::scoped_lock lock(m_CursorMutex);
            SDL_DestroySurface(std::exchange(m_CursorImage, image));
            m_CursorExtent = extent;
            m_CursorHeight = height;
            m_CursorChanged = true;
        }
        requestApply();
        return true;
    }

    void Window::applyCursor() noexcept
    {
        const std::uint32_t picture = pictureHeight(pixelSize());
        std::scoped_lock lock(m_CursorMutex);
        if (!m_CursorChanged && picture == m_CursorPictureHeight)
        {
            return;
        }
        m_CursorChanged = false;
        m_CursorPictureHeight = picture;
        SDL_Cursor* cursor = nullptr;
        if (m_CursorImage && picture != 0 && m_CursorExtent != 0)
        {
            const double scale = picture * static_cast<double>(m_CursorHeight) / m_CursorExtent;
            const int width = static_cast<int>(std::max(1., std::round(m_CursorImage->w * scale)));
            const int height = static_cast<int>(std::max(1., std::round(m_CursorImage->h * scale)));
            // Scaled premultiplied, so that the clear pixels' colours stay out of the edges.
            SDL_Surface* scaled = static_cast<std::int64_t>(width) * height <= 1 << 24 ? SDL_ScaleSurface(m_CursorImage, width, height, SDL_SCALEMODE_LINEAR) : nullptr;
            if (scaled)
            {
                for (int y = 0; y < scaled->h; y++)
                {
                    auto* row = reinterpret_cast<std::uint32_t*>(static_cast<std::uint8_t*>(scaled->pixels) + static_cast<std::ptrdiff_t>(y) * scaled->pitch);
                    for (int x = 0; x < scaled->w; x++)
                    {
                        const std::uint32_t alpha = row[x] >> 24;
                        const auto straight = [&](std::uint32_t shift)
                        {
                            return alpha ? std::min<std::uint32_t>((row[x] >> shift & 0xFF) * 255 / alpha, 255) << shift : 0;
                        };
                        row[x] = alpha << 24 | straight(16) | straight(8) | straight(0);
                    }
                }
                cursor = SDL_CreateColorCursor(scaled, 0, 0);
                SDL_DestroySurface(scaled);
            }
            if (!cursor)
            {
                logLine("platform: cursor creation failed: {}", SDL_GetError());
            }
        }
        SDL_SetCursor(cursor ? cursor : SDL_GetDefaultCursor());
        if (m_Cursor)
        {
            SDL_DestroyCursor(m_Cursor);
        }
        m_Cursor = cursor;
    }

    void Window::applyPointer() noexcept
    {
        const bool focused = (SDL_GetWindowFlags(m_Window) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_INPUT_FOCUS)) == SDL_WINDOW_INPUT_FOCUS;
        const bool captured = focused && m_MouseCaptured.load(std::memory_order_relaxed);
        if (SDL_GetWindowRelativeMouseMode(m_Window) != captured && !SDL_SetWindowRelativeMouseMode(m_Window, captured))
        {
            logLine("platform: mouse {} failed: {}", captured ? "capture" : "release", SDL_GetError());
        }
        applyCursor();
        const bool shown = !captured && m_CursorShown.load(std::memory_order_relaxed);
        if (SDL_CursorVisible() != shown)
        {
            static_cast<void>(shown ? SDL_ShowCursor() : SDL_HideCursor());
        }
        const bool typing = focused && m_TextInput.load(std::memory_order_relaxed);
        if (SDL_TextInputActive(m_Window) != typing && !(typing ? SDL_StartTextInput(m_Window) : SDL_StopTextInput(m_Window)))
        {
            logLine("platform: text input {} failed: {}", typing ? "start" : "stop", SDL_GetError());
        }
    }

    bool Window::run()
    {
        SDL_Event event;
        while (SDL_WaitEvent(&event))
        {
            switch (event.type)
            {
            case SDL_EVENT_QUIT:
            case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
                return true;
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
            case SDL_EVENT_WINDOW_MINIMIZED:
            case SDL_EVENT_WINDOW_RESTORED:
                updatePixelSize();
                updateFocus();
                break;
            case SDL_EVENT_WINDOW_FOCUS_GAINED:
            case SDL_EVENT_WINDOW_FOCUS_LOST:
                updateFocus();
                break;
            case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
                updateRefreshRate();
                updateHDR();
                break;
            case SDL_EVENT_WINDOW_HDR_STATE_CHANGED:
                updateHDR();
                break;
            case SDL_EVENT_KEY_DOWN:
            case SDL_EVENT_KEY_UP:
                // SDL's scancodes are the keys' USB HID usages.
                setKey(event.key.scancode, event.key.down);
                if (event.key.down)
                {
                    pushEditingKey(event.key.scancode);
                }
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
            case SDL_EVENT_MOUSE_BUTTON_UP:
                if (event.button.button >= SDL_BUTTON_LEFT && event.button.button <= SDL_BUTTON_X2)
                {
                    const std::uint32_t bit = 1u << (event.button.button - SDL_BUTTON_LEFT);
                    if (event.button.down)
                    {
                        m_MouseButtons.fetch_or(bit, std::memory_order_relaxed);
                    }
                    else
                    {
                        m_MouseButtons.fetch_and(~bit, std::memory_order_relaxed);
                    }
                }
                break;
            case SDL_EVENT_MOUSE_MOTION:
                m_MotionX.fetch_add(event.motion.xrel, std::memory_order_relaxed);
                m_MotionY.fetch_add(event.motion.yrel, std::memory_order_relaxed);
                updatePointer(event.motion.x, event.motion.y);
                break;
            case SDL_EVENT_WINDOW_MOUSE_ENTER: {
                float x = 0.f;
                float y = 0.f;
                SDL_GetMouseState(&x, &y);
                updatePointer(x, y);
            }
            break;
            case SDL_EVENT_WINDOW_MOUSE_LEAVE:
                m_PointerInside.store(false, std::memory_order_relaxed);
                break;
            case SDL_EVENT_KEYMAP_CHANGED:
                updateKeyCharacters();
                break;
            case SDL_EVENT_TEXT_INPUT:
                pushText(event.text.text);
                break;
            case SDL_EVENT_MOUSE_WHEEL:
                m_Wheel.fetch_add(event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -event.wheel.integer_y : event.wheel.integer_y, std::memory_order_relaxed);
                break;
            default:
                if (event.type == m_StopEvent)
                {
                    return false;
                }
                if (event.type == m_ApplyEvent)
                {
                    applyPointer();
                    applyPlacement();
                    applyFileDialog();
                }
                else if (event.type >= SDL_EVENT_DISPLAY_FIRST && event.type <= SDL_EVENT_DISPLAY_LAST)
                {
                    updateDisplays();
                }
                break;
            }
        }
        logLine("platform: event wait failed: {}", SDL_GetError());
        return false;
    }

    void Window::stop()
    {
        SDL_Event event{};
        event.type = m_StopEvent;
        SDL_PushEvent(&event);
    }
}
