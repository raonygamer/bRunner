#include "platform/SharedLibrary.hpp"

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_loadso.h>

#include <string>
#include <utility>

namespace runner::platform
{
    std::expected<SharedLibrary, std::string> SharedLibrary::Open(const std::filesystem::path& path)
    {
        const std::u8string name = path.u8string();
        SDL_SharedObject* handle = SDL_LoadObject(reinterpret_cast<const char*>(name.c_str()));
        if (!handle)
        {
            return std::unexpected(std::string(SDL_GetError()));
        }
        return SharedLibrary(handle);
    }

    SharedLibrary::SharedLibrary(SharedLibrary&& other) noexcept :
        handle(std::exchange(other.handle, nullptr))
    {
    }

    SharedLibrary& SharedLibrary::operator=(SharedLibrary&& other) noexcept
    {
        if (this != &other)
        {
            if (handle)
            {
                SDL_UnloadObject(static_cast<SDL_SharedObject*>(handle));
            }
            handle = std::exchange(other.handle, nullptr);
        }
        return *this;
    }

    SharedLibrary::~SharedLibrary()
    {
        if (handle)
        {
            SDL_UnloadObject(static_cast<SDL_SharedObject*>(handle));
        }
    }

    void SharedLibrary::Keep() noexcept
    {
        handle = nullptr;
    }

    SharedLibrary::Address SharedLibrary::FindAddress(std::string_view name) const
    {
        const std::string symbol(name);
        return handle ? SDL_LoadFunction(static_cast<SDL_SharedObject*>(handle), symbol.c_str()) : nullptr;
    }
}
