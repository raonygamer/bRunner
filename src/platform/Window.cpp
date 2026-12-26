#include <runner/platform/Window.hpp>

#include "platform/SDLSession.hpp"
#include <runner/Log.hpp>
#ifdef __ANDROID__
#include "platform/android/Waydroid.hpp"
#endif

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <string>
#include <string_view>
#include <utility>

namespace runner::platform
{
    /// Keeps the native filters and callback alive independently of the window.
    ///
    /// @note The type must be complete before the Window constructor can unwind and destroy a pending request.
    struct Window::FileDialog
    {
        std::string Title;                                 ///< Caption displayed by the native chooser.
        std::vector<FileKind> Kinds;                       ///< Owned labels and extension patterns backing the native filters.
        std::vector<SDL_DialogFileFilter> Filters;         ///< Native filter records borrowing strings from Kinds.
        std::function<void(std::filesystem::path)> Chosen; ///< Completion callback receiving one path or an empty path.
        /// Flag cleared before delivery so the callback can open another dialog.
        std::shared_ptr<std::atomic<bool>> Showing;
    };

    namespace
    {
        /// SDL delivers application lifecycle notifications only to event watchers.
        /// @param data Window generation, retained until the watch is removed.
        /// @param event Notification delivered before the Android event pump can block.
        /// @return Always true. The renderer retires its own resources on the GPU thread.
        bool SDLCALL WatchSurface(void* data, SDL_Event* event)
        {
            if (event->type == SDL_EVENT_WILL_ENTER_BACKGROUND || event->type == SDL_EVENT_DID_ENTER_FOREGROUND)
            {
                auto& generation = *static_cast<std::atomic<std::uint32_t>*>(data);
                const bool foreground = event->type == SDL_EVENT_DID_ENTER_FOREGROUND;
                const auto value = generation.load(std::memory_order_relaxed);
                if (static_cast<bool>(value & 1u) != foreground)
                    generation.fetch_add(1, std::memory_order_release);
            }
            return true;
        }
    }

    std::unique_ptr<Window> Window::Create(std::string_view title, PixelSize size)
    {
        if (!SDL_InitSubSystem(SDL_INIT_VIDEO))
        {
            LogLine("platform: display unavailable: {}", SDL_GetError());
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
            LogLine("platform: window creation failed: {}", SDL_GetError());
            if (window)
            {
                SDL_DestroyWindow(window);
            }
            QuitSubsystem(SDL_INIT_VIDEO);
            return nullptr;
        }
#ifndef __ANDROID__
        if (const char* base = SDL_GetBasePath())
        {
            if (auto* icon = SDL_LoadPNG((std::string(base) + "brunner.png").c_str()))
            {
                SDL_SetWindowIcon(window, icon);
                SDL_DestroySurface(icon);
            }
        }
#endif
        std::unique_ptr<Window> result(new Window(window, events));
        if (!SDL_AddEventWatch(WatchSurface, &result->surfaceGeneration))
            LogLine("platform: surface watch failed: {}", SDL_GetError());
        result->UpdatePixelSize();
        result->UpdateKeyCharacters();
        result->UpdateDisplays();
        return result;
    }

    Window::Window(SDL_Window* sdlWindow, std::uint32_t events) noexcept :
        window(sdlWindow),
        stopEvent(events),
        applyEvent(events + 1)
    {
    }

    Window::~Window()
    {
        SDL_RemoveEventWatch(WatchSurface, &surfaceGeneration);
        if (cursor)
        {
            SDL_SetCursor(SDL_GetDefaultCursor());
            SDL_DestroyCursor(cursor);
        }
        SDL_DestroySurface(cursorImage);
        SDL_DestroyWindow(window);
        QuitSubsystem(SDL_INIT_VIDEO);
    }

    void Window::SetTitle(std::string_view title)
    {
        const std::string titleText(title);
        SDL_SetWindowTitle(window, titleText.c_str());
    }

    std::vector<const char*> Window::GetVulkanInstanceExtensions() const
    {
        Uint32 count = 0;
        const char* const* names = SDL_Vulkan_GetInstanceExtensions(&count);
        if (!names)
        {
            return {};
        }
        return { names, names + count };
    }

    VkSurfaceKHR Window::CreateVulkanSurface(VkInstance instance) const
    {
        VkSurfaceKHR surface = VK_NULL_HANDLE;
#ifdef __ANDROID__
        // SDL clears the property before releasing its ANativeWindow. Keep it
        // alive until Vulkan has taken its own reference.
        const auto properties = SDL_GetWindowProperties(window);
        if (!SDL_LockProperties(properties))
            return VK_NULL_HANDLE;
        const bool created = HasSurface() && SDL_Vulkan_CreateSurface(window, instance, nullptr, &surface);
        SDL_UnlockProperties(properties);
#else
        const bool created = SDL_Vulkan_CreateSurface(window, instance, nullptr, &surface);
#endif
        if (!created)
        {
            LogLine("platform: Vulkan surface creation failed: {}", SDL_GetError());
            return VK_NULL_HANDLE;
        }
        return surface;
    }

    bool Window::HasSurface() const noexcept
    {
        if (!GetSurfaceGeneration())
            return false;
#ifdef __ANDROID__
        return SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER, nullptr) != nullptr;
#else
        return true;
#endif
    }

    PixelSize Window::GetPixelSize() const noexcept
    {
        const std::uint64_t packed = pixelSize.load(std::memory_order_relaxed);
        return { static_cast<std::uint32_t>(packed >> 32), static_cast<std::uint32_t>(packed) };
    }

    void Window::UpdatePixelSize() noexcept
    {
        int width = 0;
        int height = 0;
        if ((SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) == 0)
        {
            SDL_GetWindowSizeInPixels(window, &width, &height);
        }
        pixelSize.store(std::uint64_t(static_cast<std::uint32_t>(width)) << 32 | static_cast<std::uint32_t>(height), std::memory_order_relaxed);
    }

    namespace
    {
        /// Minimum advertised fullscreen width, matching the console's 640-pixel frame.
        constexpr std::uint32_t LeastModeWidth = 640;

        /// Converts a display mode from logical dimensions to physical pixels.
        ///
        /// @param mode Desktop or fullscreen mode reported by SDL.
        /// @return Rounded dimensions using unit density if the mode lacks a valid density.
        PixelSize Pixels(const SDL_DisplayMode& mode) noexcept
        {
            const float density = mode.pixel_density > 0.f ? mode.pixel_density : 1.f;
            return { static_cast<std::uint32_t>(std::lround(static_cast<float>(mode.w) * density)), static_cast<std::uint32_t>(std::lround(static_cast<float>(mode.h) * density)) };
        }
    }

    std::vector<DisplayInfo> Window::GetDisplays() const
    {
        const std::lock_guard lock(displayMutex);
        return displays;
    }

    void Window::UpdateDisplays()
    {
        std::vector<DisplayInfo> found;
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
                display.Desktop = Pixels(*desktop);
                display.RefreshRate = desktop->refresh_rate;
            }
            int modeCount = 0;
            if (SDL_DisplayMode** const modes = SDL_GetFullscreenDisplayModes(ids[index], &modeCount))
            {
                for (int mode = 0; mode < modeCount; mode++)
                {
                    const PixelSize size = Pixels(*modes[mode]);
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
            found.push_back(std::move(display));
        }
        SDL_free(ids);
        {
            const std::lock_guard lock(displayMutex);
            displays = std::move(found);
        }
        UpdateRefreshRate();
        UpdateHDR();
    }

    void Window::UpdateHDR()
    {
        const SDL_PropertiesID properties = SDL_GetWindowProperties(window);
        WindowHDR reported;
        reported.Enabled = SDL_GetBooleanProperty(properties, SDL_PROP_WINDOW_HDR_ENABLED_BOOLEAN, false);
        reported.SDRWhite = SDL_GetFloatProperty(properties, SDL_PROP_WINDOW_SDR_WHITE_LEVEL_FLOAT, 1.f);
        reported.Headroom = SDL_GetFloatProperty(properties, SDL_PROP_WINDOW_HDR_HEADROOM_FLOAT, 1.f);
        const std::lock_guard lock(displayMutex);
        hdr = reported;
    }

    WindowHDR Window::GetHDR() const
    {
        const std::lock_guard lock(displayMutex);
        return hdr;
    }

    void Window::UpdateRefreshRate() noexcept
    {
        const SDL_DisplayMode* const mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window));
        refreshRate.store(mode ? mode->refresh_rate : 0.f, std::memory_order_relaxed);
    }

    void Window::Place(WindowPlacement layout)
    {
        {
            const std::lock_guard lock(displayMutex);
            placement = std::move(layout);
        }
        RequestApply();
    }

    void Window::ApplyPlacement()
    {
        std::optional<WindowPlacement> pending;
        {
            const std::lock_guard lock(displayMutex);
            pending = std::exchange(placement, std::nullopt);
        }
        if (!pending)
        {
            return;
        }
        int count = 0;
        SDL_DisplayID* const ids = SDL_GetDisplays(&count);
        SDL_DisplayID display = SDL_GetPrimaryDisplay();
        for (int index = 0; ids && index < count; index++)
        {
            const char* const name = SDL_GetDisplayName(ids[index]);
            if (name && pending->Display == name)
            {
                display = ids[index];
                break;
            }
        }
        SDL_free(ids);
        const auto centre = static_cast<int>(SDL_WINDOWPOS_CENTERED_DISPLAY(display));
        WindowMode mode = pending->Mode;
        if (mode == WindowMode::Fullscreen)
        {
            PixelSize size = pending->Size;
            if (size.Width == 0 || size.Height == 0)
            {
                const SDL_DisplayMode* const desktop = SDL_GetDesktopDisplayMode(display);
                size = desktop ? Pixels(*desktop) : PixelSize{};
            }
            SDL_DisplayMode chosen{};
            if (size.Width != 0 && SDL_GetClosestFullscreenDisplayMode(display, static_cast<int>(size.Width), static_cast<int>(size.Height), 0.f, true, &chosen) && SDL_SetWindowFullscreenMode(window, &chosen) && SDL_SetWindowFullscreen(window, true))
            {
                LogLine("platform: fullscreen {}x{}", size.Width, size.Height);
                return;
            }
            // The desktop's size at least, where the display has no such mode.
            LogLine("platform: fullscreen {}x{} failed: {}; using borderless", size.Width, size.Height, SDL_GetError());
            mode = WindowMode::Borderless;
        }
        if (mode == WindowMode::Borderless)
        {
            // Fullscreen on the display the window is on.
            SDL_SetWindowFullscreen(window, false);
            SDL_SetWindowPosition(window, centre, centre);
            if (!SDL_SetWindowFullscreenMode(window, nullptr) || !SDL_SetWindowFullscreen(window, true))
            {
                LogLine("platform: borderless failed: {}", SDL_GetError());
            }
            return;
        }
        SDL_SetWindowFullscreen(window, false);
        if (pending->Size.Width != 0 && pending->Size.Height != 0)
        {
            // The size asked for is the drawable area's, in pixels.
            const float density = SDL_GetWindowPixelDensity(window) > 0.f ? SDL_GetWindowPixelDensity(window) : 1.f;
            SDL_SetWindowSize(window, static_cast<int>(std::lround(static_cast<float>(pending->Size.Width) / density)), static_cast<int>(std::lround(static_cast<float>(pending->Size.Height) / density)));
        }
        SDL_SetWindowPosition(window, centre, centre);
    }

    void Window::UpdateFocus() noexcept
    {
        const bool hasFocus = (SDL_GetWindowFlags(window) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_INPUT_FOCUS)) == SDL_WINDOW_INPUT_FOCUS;
        // Until it first has the focus, the window counts as focused: a compositor may show
        // it, and so give it the focus, only once a frame is presented into it.
        hadFocus = hadFocus || hasFocus;
        focused.store(hasFocus || !hadFocus, std::memory_order_relaxed);
        if (!hasFocus)
        {
            Release();
        }
        ApplyPointer();
    }

    bool Window::IsKeyHeld(std::uint32_t usage) const noexcept
    {
        return usage < KeyCount && (keys[usage / 64].load(std::memory_order_relaxed) >> usage % 64 & 1) != 0;
    }

    void Window::SetKey(std::uint32_t usage, bool held) noexcept
    {
        if (usage >= KeyCount)
        {
            return;
        }
        const std::uint64_t bit = std::uint64_t(1) << usage % 64;
        if (held)
        {
            keys[usage / 64].fetch_or(bit, std::memory_order_relaxed);
        }
        else
        {
            keys[usage / 64].fetch_and(~bit, std::memory_order_relaxed);
        }
    }

    void Window::UpdateKeyCharacters() noexcept
    {
        for (std::uint32_t usage = 0; usage < KeyCount; usage++)
        {
            const SDL_Keycode key = SDL_GetKeyFromScancode(static_cast<SDL_Scancode>(usage), SDL_KMOD_NONE, false);
            // Keys that type a character are named by it; the others carry SDLK_SCANCODE_MASK.
            const bool typed = (key & SDLK_SCANCODE_MASK) == 0 && key >= 0x20 && key != 0x7F;
            keyCharacters[usage].store(typed ? static_cast<char32_t>(key) : 0, std::memory_order_relaxed);
        }
    }

    PointerMotion Window::TakeMotion() noexcept
    {
        return { motionX.exchange(0.f, std::memory_order_relaxed), motionY.exchange(0.f, std::memory_order_relaxed), wheel.exchange(0, std::memory_order_relaxed) };
    }

    void Window::Release() noexcept
    {
        for (auto& keyWord : keys)
        {
            keyWord.store(0, std::memory_order_relaxed);
        }
        mouseButtons.store(0, std::memory_order_relaxed);
        static_cast<void>(TakeMotion());
    }

    bool Window::ChooseFile(std::string title, std::vector<FileKind> kinds, std::function<void(std::filesystem::path)> chosen)
    {
        if (choosingFile->exchange(true))
        {
            return false;
        }
        auto dialog = std::make_unique<FileDialog>(FileDialog{ std::move(title), std::move(kinds), {}, std::move(chosen), choosingFile });
        {
            const std::lock_guard lock(displayMutex);
            fileDialog = std::move(dialog);
        }
        RequestApply();
        return true;
    }

    void Window::ApplyFileDialog()
    {
        std::unique_ptr<FileDialog> dialog;
        {
            const std::lock_guard lock(displayMutex);
            dialog = std::move(fileDialog);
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
        SDL_SetPointerProperty(properties, SDL_PROP_FILE_DIALOG_WINDOW_POINTER, window);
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
                LogLine("platform: file dialog failed: {}", SDL_GetError());
            }
            else if (files[0])
            {
                const std::string_view selected = files[0];
                chosen = std::filesystem::path(std::u8string(selected.begin(), selected.end()));
            }
            // Cleared first, so that the chooser may ask again from its callback.
            owned->Showing->store(false);
            owned->Chosen(std::move(chosen));
        }, dialog.release(), properties
        );
        SDL_DestroyProperties(properties);
    }

    void Window::RequestApply() noexcept
    {
        SDL_Event event{};
        event.type = applyEvent;
        SDL_PushEvent(&event);
    }

    void Window::SetMouseCaptured(bool captured) noexcept
    {
        if (mouseCaptured.exchange(captured, std::memory_order_relaxed) != captured)
        {
            RequestApply();
        }
    }

    void Window::SetCursorShown(bool shown) noexcept
    {
        if (cursorShown.exchange(shown, std::memory_order_relaxed) != shown)
        {
            RequestApply();
        }
    }

    void Window::SetTextInput(bool on) noexcept
    {
        if (textInput.exchange(on, std::memory_order_relaxed) == on)
        {
            return;
        }
        {
            std::scoped_lock lock(textMutex);
            text.clear();
        }
        RequestApply();
    }

    std::optional<char32_t> Window::TakeText() noexcept
    {
        std::scoped_lock lock(textMutex);
        if (text.empty())
        {
            return std::nullopt;
        }
        const char32_t character = text.front();
        text.pop_front();
        return character;
    }

    void Window::PushText(const char* typed)
    {
        if (!typed || !textInput.load(std::memory_order_relaxed))
            return;
        std::scoped_lock lock(textMutex);
        // A paste must never synthesize editing commands or submit a form. Keep the
        // whole committed run together even when the title polls on a different thread.
        while (*typed && text.size() < TextCapacity && textInput.load(std::memory_order_relaxed))
        {
            const Uint32 character = SDL_StepUTF8(&typed, nullptr);
            if (character < 32 || character == 127)
                break;
            text.push_back(static_cast<char32_t>(character));
        }
    }

    void Window::PasteText()
    {
        if (!textInput.load(std::memory_order_relaxed) || !IsFocused() || !SDL_TextInputActive(window))
            return;
        std::unique_ptr<char, decltype(&SDL_free)> clipboard(SDL_GetClipboardText(), SDL_free);
        PushText(clipboard.get());
    }

    void Window::PushEditingKey(std::uint32_t usage)
    {
        if (!textInput.load(std::memory_order_relaxed))
        {
            return;
        }
        switch (usage)
        {
        case SDL_SCANCODE_BACKSPACE:
            PushCharacter(U'\b');
            break;
        case SDL_SCANCODE_RETURN:
        case SDL_SCANCODE_KP_ENTER:
            PushCharacter(U'\r');
            break;
        default:
            break;
        }
    }

    void Window::PushCharacter(char32_t character)
    {
        std::scoped_lock lock(textMutex);
        if (text.size() < TextCapacity)
        {
            text.push_back(character);
        }
    }

    std::optional<PointerPlace> Window::GetPointer() const noexcept
    {
        if (!pointerInside.load(std::memory_order_relaxed))
        {
            return std::nullopt;
        }
        PointerPlace place = { pointerX.load(std::memory_order_relaxed), pointerY.load(std::memory_order_relaxed) };
        const PixelSize size = GetPixelSize();
        const float aspect = pictureAspect.load(std::memory_order_relaxed);
        if (aspect <= 0.f || size.Width == 0 || size.Height == 0)
        {
            return place;
        }
        // As the renderer fits the picture: its full height in a wider window, its full width
        // in a narrower one.
        const float windowAspect = static_cast<float>(size.Width) / static_cast<float>(size.Height);
        if (windowAspect > aspect)
        {
            place.X = (place.X - 0.5f) * windowAspect / aspect + 0.5f;
        }
        else
        {
            place.Y = (place.Y - 0.5f) * aspect / windowAspect + 0.5f;
        }
        return place;
    }

    void Window::UpdatePointer(float x, float y) noexcept
    {
        int width = 0;
        int height = 0;
        if (!SDL_GetWindowSize(window, &width, &height) || width <= 0 || height <= 0)
        {
            return;
        }
        // In the window's points, as SDL reports the pointer.
        pointerX.store(x / static_cast<float>(width), std::memory_order_relaxed);
        pointerY.store(y / static_cast<float>(height), std::memory_order_relaxed);
        pointerInside.store(true, std::memory_order_relaxed);
    }

    std::uint32_t Window::PictureHeight(PixelSize size) const noexcept
    {
        const float aspect = pictureAspect.load(std::memory_order_relaxed);
        if (aspect <= 0.f)
        {
            return size.Height;
        }
        return std::min(size.Height, static_cast<std::uint32_t>(static_cast<float>(size.Width) / aspect));
    }

    bool Window::SetCursorImage(std::string_view path, float height)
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
                LogLine("platform: cursor {} unreadable: {}", file, SDL_GetError());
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
            std::scoped_lock lock(cursorMutex);
            SDL_DestroySurface(std::exchange(cursorImage, image));
            cursorExtent = extent;
            cursorHeight = height;
            cursorChanged = true;
        }
        RequestApply();
        return true;
    }

    void Window::ApplyCursor() noexcept
    {
        const std::uint32_t picture = PictureHeight(GetPixelSize());
        std::scoped_lock lock(cursorMutex);
        if (!cursorChanged && picture == cursorPictureHeight)
        {
            return;
        }
        cursorChanged = false;
        cursorPictureHeight = picture;
        SDL_Cursor* created = nullptr;
        if (cursorImage && picture != 0 && cursorExtent != 0)
        {
            const double scale = picture * static_cast<double>(cursorHeight) / cursorExtent;
            const int width = static_cast<int>(std::max(1., std::round(cursorImage->w * scale)));
            const int height = static_cast<int>(std::max(1., std::round(cursorImage->h * scale)));
            // Scaled premultiplied, so that the clear pixels' colours stay out of the edges.
            SDL_Surface* scaled = static_cast<std::int64_t>(width) * height <= 1 << 24 ? SDL_ScaleSurface(cursorImage, width, height, SDL_SCALEMODE_LINEAR) : nullptr;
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
                created = SDL_CreateColorCursor(scaled, 0, 0);
                SDL_DestroySurface(scaled);
            }
            if (!created)
            {
                LogLine("platform: cursor creation failed: {}", SDL_GetError());
            }
        }
        SDL_SetCursor(created ? created : SDL_GetDefaultCursor());
        if (cursor)
        {
            SDL_DestroyCursor(cursor);
        }
        cursor = created;
    }

    void Window::ApplyPointer() noexcept
    {
        const bool hasFocus = (SDL_GetWindowFlags(window) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_INPUT_FOCUS)) == SDL_WINDOW_INPUT_FOCUS;
        // Waydroid does not forward captured pointer deltas. Keep the
        // compositor cursor and consume motion from ordinary Android events.
        bool freePointer = false;
#ifdef __ANDROID__
        freePointer = waydroid::IsActive();
#endif
        const bool captured = !freePointer && !panelActive && hasFocus && mouseCaptured.load(std::memory_order_relaxed);
        if (SDL_GetWindowRelativeMouseMode(window) != captured && !SDL_SetWindowRelativeMouseMode(window, captured))
        {
            LogLine("platform: mouse {} failed: {}", captured ? "capture" : "release", SDL_GetError());
        }
        ApplyCursor();
        const bool shown = freePointer || panelActive || (!captured && cursorShown.load(std::memory_order_relaxed));
        if (SDL_CursorVisible() != shown)
        {
            static_cast<void>(shown ? SDL_ShowCursor() : SDL_HideCursor());
        }
        const bool typing = hasFocus && textInput.load(std::memory_order_relaxed);
        if (SDL_TextInputActive(window) != typing && !(typing ? SDL_StartTextInput(window) : SDL_StopTextInput(window)))
        {
            LogLine("platform: text input {} failed: {}", typing ? "start" : "stop", SDL_GetError());
        }
    }

    void Window::SetPanelHandler(std::function<bool(const PanelEvent&)> handler)
    {
        panelHandler = std::move(handler);
        if (!panelHandler)
        {
            SetPanelActive(false);
        }
    }

    void Window::SetPanelActive(bool active)
    {
        if (panelActive != active)
        {
            panelActive = active;
            Release();
            ApplyPointer();
        }
    }

    bool Window::Run()
    {
        using Clock = std::chrono::steady_clock;
        Clock::time_point next{};
        SDL_Event event;
        for (;;)
        {
            if (panelHandler)
            {
                const auto now = Clock::now();
                if (now >= next)
                {
                    next = now + std::chrono::microseconds(16667);
                    panelHandler({ .Pointer = { pointerX.load(), pointerY.load() } });
                }
                const auto wait = std::max(std::chrono::milliseconds::zero(), std::chrono::ceil<std::chrono::milliseconds>(next - Clock::now()));
                if (!SDL_WaitEventTimeout(&event, static_cast<int>(wait.count())))
                {
                    continue;
                }
            }
            else if (!SDL_WaitEvent(&event))
            {
                break;
            }
            switch (event.type)
            {
            case SDL_EVENT_QUIT:
            case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
                return true;
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
            case SDL_EVENT_WINDOW_MINIMIZED:
            case SDL_EVENT_WINDOW_RESTORED:
                UpdatePixelSize();
                UpdateFocus();
                break;
            case SDL_EVENT_WINDOW_FOCUS_GAINED:
            case SDL_EVENT_WINDOW_FOCUS_LOST:
                UpdateFocus();
                break;
            case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
                UpdateRefreshRate();
                UpdateHDR();
                break;
            case SDL_EVENT_WINDOW_HDR_STATE_CHANGED:
                UpdateHDR();
                break;
            case SDL_EVENT_KEY_DOWN:
            case SDL_EVENT_KEY_UP:
                if (panelHandler && event.key.down && !event.key.repeat && panelHandler({ .Type = PanelEvent::Kind::Key, .Key = static_cast<std::uint32_t>(event.key.scancode), .Shift = (event.key.mod & SDL_KMOD_SHIFT) != 0, .Pointer = {} }))
                {
                    break;
                }
                if (panelActive || (panelHandler && event.key.repeat))
                {
                    break;
                }
                // SDL's scancodes are the keys' USB HID usages.
                SetKey(event.key.scancode, event.key.down);
                if (event.key.down)
                {
                    const auto modifiers = event.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_SHIFT | SDL_KMOD_ALT | SDL_KMOD_GUI);
                    if (!event.key.repeat && ((event.key.key == SDLK_V && (modifiers & SDL_KMOD_CTRL) && !(modifiers & (SDL_KMOD_ALT | SDL_KMOD_GUI))) ||
                                              (event.key.key == SDLK_INSERT && (modifiers & SDL_KMOD_SHIFT) && !(modifiers & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)))))
                        PasteText();
                    else
                        PushEditingKey(event.key.scancode);
                }
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
            case SDL_EVENT_MOUSE_BUTTON_UP:
                if (panelActive)
                {
                    if (event.button.button == SDL_BUTTON_LEFT)
                    {
                        UpdatePointer(event.button.x, event.button.y);
                        panelHandler({ .Type = event.button.down ? PanelEvent::Kind::Click : PanelEvent::Kind::Release, .Pointer = { pointerX.load(), pointerY.load() } });
                    }
                    break;
                }
                if (event.button.button >= SDL_BUTTON_LEFT && event.button.button <= SDL_BUTTON_X2)
                {
                    const std::uint32_t bit = 1u << (event.button.button - SDL_BUTTON_LEFT);
                    if (event.button.down)
                    {
                        mouseButtons.fetch_or(bit, std::memory_order_relaxed);
                    }
                    else
                    {
                        mouseButtons.fetch_and(~bit, std::memory_order_relaxed);
                    }
                }
                break;
            case SDL_EVENT_MOUSE_MOTION:
                if (panelActive)
                {
                    UpdatePointer(event.motion.x, event.motion.y);
                    break;
                }
                motionX.fetch_add(event.motion.xrel, std::memory_order_relaxed);
                motionY.fetch_add(event.motion.yrel, std::memory_order_relaxed);
                UpdatePointer(event.motion.x, event.motion.y);
                break;
            case SDL_EVENT_WINDOW_MOUSE_ENTER: {
                float x = 0.f;
                float y = 0.f;
                SDL_GetMouseState(&x, &y);
                UpdatePointer(x, y);
            }
            break;
            case SDL_EVENT_WINDOW_MOUSE_LEAVE:
                pointerInside.store(false, std::memory_order_relaxed);
                break;
            case SDL_EVENT_KEYMAP_CHANGED:
                UpdateKeyCharacters();
                break;
            case SDL_EVENT_TEXT_INPUT:
                if (!panelActive)
                {
                    PushText(event.text.text);
                }
                break;
            case SDL_EVENT_MOUSE_WHEEL:
                if (panelActive)
                {
                    panelHandler({ .Type = PanelEvent::Kind::Wheel, .Scroll = event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -event.wheel.integer_y : event.wheel.integer_y, .Pointer = { pointerX.load(), pointerY.load() } });
                    break;
                }
                wheel.fetch_add(event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -event.wheel.integer_y : event.wheel.integer_y, std::memory_order_relaxed);
                break;
            default:
                if (event.type == stopEvent)
                {
                    return false;
                }
                if (event.type == applyEvent)
                {
                    ApplyPointer();
                    ApplyPlacement();
                    ApplyFileDialog();
                }
                else if (event.type >= SDL_EVENT_DISPLAY_FIRST && event.type <= SDL_EVENT_DISPLAY_LAST)
                {
                    UpdateDisplays();
                }
                break;
            }
        }
        LogLine("platform: event wait failed: {}", SDL_GetError());
        return false;
    }

    void Window::Stop()
    {
        SDL_Event event{};
        event.type = stopEvent;
        SDL_PushEvent(&event);
    }
}
