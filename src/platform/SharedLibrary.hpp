#pragma once

#include <expected>
#include <filesystem>
#include <string>
#include <string_view>

namespace runner::platform
{
    // A shared library loaded at run time: a .so on Linux, a .dll on Windows.
    class SharedLibrary
    {
    public:
        // Loads the library at path, or says why it cannot.
        static std::expected<SharedLibrary, std::string> Open(const std::filesystem::path& path);

        SharedLibrary(SharedLibrary&& other) noexcept;
        SharedLibrary& operator=(SharedLibrary&& other) noexcept;
        SharedLibrary(const SharedLibrary&) = delete;
        SharedLibrary& operator=(const SharedLibrary&) = delete;
        // Unloads the library, unless it was kept.
        ~SharedLibrary();

        // The function the library exports as name, or null.
        template <typename FunctionPointer>
        FunctionPointer FindFunction(std::string_view name) const
        {
            return reinterpret_cast<FunctionPointer>(FindAddress(name));
        }

        // Keeps the library loaded until the process exits, for code of it that stays in use:
        // hooks, functions bound to the title's. Its functions are no longer looked up after.
        void Keep() noexcept;

        // This system as mods' manifests name it in their "executables": "linux" or "windows".
        static std::string_view GetSystemName() noexcept;

    private:
        explicit SharedLibrary(void* loaded) noexcept :
            handle(loaded)
        {
        }

        using Address = void (*)();
        Address FindAddress(std::string_view name) const;

        void* handle = nullptr;
    };
}
