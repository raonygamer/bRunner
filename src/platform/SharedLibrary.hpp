#pragma once

#include <expected>
#include <filesystem>
#include <string>
#include <string_view>

namespace brunner::platform
{
    // A shared library loaded at run time: a .so on Linux, a .dll on Windows.
    class SharedLibrary
    {
    public:
        // Loads the library at path, or says why it cannot.
        static std::expected<SharedLibrary, std::string> open(const std::filesystem::path& path);

        SharedLibrary(SharedLibrary&& other) noexcept;
        SharedLibrary& operator=(SharedLibrary&& other) noexcept;
        SharedLibrary(const SharedLibrary&) = delete;
        SharedLibrary& operator=(const SharedLibrary&) = delete;
        // Unloads the library, unless it was kept.
        ~SharedLibrary();

        // The function the library exports as name, or null.
        template <typename Function>
        Function function(std::string_view name) const
        {
            return reinterpret_cast<Function>(address(name));
        }

        // Keeps the library loaded until the process exits, for code of it that stays in use:
        // hooks, functions bound to the title's. Its functions are no longer looked up after.
        void keep() noexcept;

        // The file name a library has on this system: mod.so or mod.dll for "mod".
        static std::string fileName(std::string_view stem);

        // This system as mods' manifests name it in their "os" lists: "linux" or "windows".
        static std::string_view systemName() noexcept;

    private:
        explicit SharedLibrary(void* handle) noexcept :
            m_Handle(handle)
        {
        }

        using Address = void (*)();
        Address address(std::string_view name) const;

        void* m_Handle = nullptr;
    };
}
