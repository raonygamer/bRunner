#pragma once

#include <runner/Export.hpp>
#include <runner/platform/NativeFile.hpp>

#include <expected>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>

/// Native shared library loading and symbol resolution.
namespace runner::platform
{
    /// A shared library loaded at run time: a .so on Linux, a .dll on Windows.
    class RUNNER_API SharedLibrary
    {
    public:
        /// Loads a shared library for symbol lookup.
        ///
        /// @param path Native path to the library.
        /// @return An owning handle or the loader's error message.
        static std::expected<SharedLibrary, std::string> Open(const std::filesystem::path& path);

        /// Loads a package member, retaining any native resources until the module closes.
        /// @param file Library in a loose package or a mounted archive.
        /// @return An owning handle or a diagnostic from the package or native loader.
        static std::expected<SharedLibrary, std::string> OpenPackage(const package::Path& file);

        /// Takes over the loaded module.
        ///
        /// @param other Source left without a handle.
        SharedLibrary(SharedLibrary&& other) noexcept;
        /// Releases the current module and takes ownership of another.
        ///
        /// @param other Source left empty unless assigned to itself.
        /// @return This owner after transfer.
        SharedLibrary& operator=(SharedLibrary&& other) noexcept;
        /// Prevents two owners from unloading one reference.
        SharedLibrary(const SharedLibrary&) = delete;
        /// Prevents two owners from unloading one reference.
        SharedLibrary& operator=(const SharedLibrary&) = delete;
        /// Unloads the library, unless it was kept.
        ~SharedLibrary();

        /// Looks up a callable export.
        ///
        /// @note The caller must supply the export's actual signature and keep the library loaded while using it.
        /// @tparam FunctionPointer Host function pointer type including the calling convention.
        /// @param name Exact exported symbol name.
        /// @return The function or null if the export or handle is absent.
        template <typename FunctionPointer>
        FunctionPointer FindFunction(std::string_view name) const
        {
            return reinterpret_cast<FunctionPointer>(FindAddress(name));
        }

        /// Keeps callbacks mapped through title and kernel teardown.
        ///
        /// @note Relinquishes the handle, ending lookups through this object.
        void Keep() noexcept;

        /// Releases the loader reference and checks whether the module left the process.
        ///
        /// @return False without a handle or when another reference or the system keeps it loaded, as with unique
        ///         symbols or thread-local destructors on Linux.
        bool Unload() noexcept;

        /// Selects the executable key used in mod manifests.
        ///
        /// @return The platform key used to select a binary for this system and architecture.
        static std::string_view GetSystemName() noexcept;

    private:
        /// Adopts a successful native load.
        ///
        /// @param opened Owning loader handle.
        /// @param libraryPath File to probe when checking for final unload.
        SharedLibrary(void* opened, std::filesystem::path libraryPath) noexcept :
            handle(opened),
            path(std::move(libraryPath))
        {
        }

        /// Untyped function address returned by the host loader.
        using Address = void (*)();
        /// Resolves an export on a live handle.
        ///
        /// @param name Unmangled or decorated name exactly as exported.
        /// @return Null for a missing handle or unknown symbol.
        Address FindAddress(std::string_view name) const;
        /// Releases the native reference, if any, and clears the handle.
        void Close() noexcept;

        std::shared_ptr<NativeFile> backing; ///< Owned filename and dependencies for an archived module.
        void* handle = nullptr;              ///< Loader reference, null after transfer, release or Keep.
        std::filesystem::path path;          ///< Module filename for probing residency after close.
    };
}
