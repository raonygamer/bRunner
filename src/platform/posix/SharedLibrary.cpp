#include <runner/platform/SharedLibrary.hpp>

#include <dlfcn.h>

namespace runner::platform
{
    std::expected<SharedLibrary, std::string> SharedLibrary::Open(const std::filesystem::path& path)
    {
        void* handle = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!handle)
        {
            const char* error = dlerror();
            return std::unexpected(std::string(error ? error : "unknown error"));
        }
        return SharedLibrary(handle, path);
    }

    SharedLibrary::Address SharedLibrary::FindAddress(std::string_view name) const
    {
        if (!handle)
        {
            return nullptr;
        }
        const std::string symbol(name);
        return reinterpret_cast<Address>(dlsym(handle, symbol.c_str()));
    }

    void SharedLibrary::Close() noexcept
    {
        if (handle)
        {
            dlclose(handle);
            handle = nullptr;
        }
    }

    bool SharedLibrary::Unload() noexcept
    {
        if (!handle)
        {
            return false;
        }
        Close();
        // Opened again only where it is still there, then closed again.
        void* const remaining = dlopen(path.c_str(), RTLD_LAZY | RTLD_NOLOAD);
        if (remaining)
        {
            dlclose(remaining);
        }
        return remaining == nullptr;
    }

    std::string_view SharedLibrary::GetSystemName() noexcept
    {
#ifdef __ANDROID__
        return "android";
#elif defined(__aarch64__)
        return "linux-aarch64";
#else
        return "linux";
#endif
    }
}
