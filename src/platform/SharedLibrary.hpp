#pragma once

#include <expected>
#include <filesystem>
#include <string>
#include <string_view>

namespace runner::platform
{
    /// Owns a run-time reference to a shared library, a .so on Linux or a .dll on Windows.
    class SharedLibrary
    {
    public:
        /// Loads a library for looking up exported functions.
        ///
        /// @param path Path or library name accepted by the host loader.
        /// @return An owner of the loaded module or the system loader diagnostic.
        static std::expected<SharedLibrary, std::string> Open(const std::filesystem::path& path);

        /// Transfers ownership, leaving the source unable to resolve symbols.
        ///
        /// @param other Library owner to empty.
        SharedLibrary(SharedLibrary&& other) noexcept;
        /// Releases the current library and takes ownership of the source library.
        ///
        /// @param other Library owner to empty.
        /// @return This owner after the transfer.
        SharedLibrary& operator=(SharedLibrary&& other) noexcept;
        /// Prevents a second owner from unloading the same module.
        SharedLibrary(const SharedLibrary&) = delete;
        /// Prevents copying the module handle without acquiring another reference.
        SharedLibrary& operator=(const SharedLibrary&) = delete;
        /// Releases the loaded module unless Keep() or a move relinquished ownership.
        ~SharedLibrary();

        /// Looks up a function by its exported name.
        ///
        /// @tparam FunctionPointer Pointer type including the calling convention.
        /// @param name Exported symbol name.
        /// @return The exported function or null if the library or symbol is unavailable.
        /// @note The caller must use the export's actual signature and keep the library loaded while using the
        ///       result.
        template <typename FunctionPointer>
        FunctionPointer FindFunction(std::string_view name) const
        {
            return reinterpret_cast<FunctionPointer>(FindAddress(name));
        }

        /// Leaves the library loaded until process exit and disables further lookups through this object.
        ///
        /// Use this for hooks and title bindings that remain callable beyond the lifetime of the loader.
        void Keep() noexcept;

        /// Identifies this host in the executables section of a mod manifest.
        ///
        /// @return The platform key, linux or windows.
        static std::string_view GetSystemName() noexcept;

    private:
        /// Takes responsibility for one successful library load.
        ///
        /// @param loaded Handle returned by the system loader.
        explicit SharedLibrary(void* loaded) noexcept :
            handle(loaded)
        {
        }

        /// Untyped function pointer returned by the symbol lookup.
        using Address = void (*)();
        /// Resolves a function before casting it to the caller's signature.
        ///
        /// @param name Exported symbol name.
        /// @return Function address, or null for a missing symbol or relinquished handle.
        Address FindAddress(std::string_view name) const;

        void* handle = nullptr; ///< Owned loader reference, or null after a move or Keep().
    };
}
