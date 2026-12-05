#include "platform/SharedLibrary.hpp"

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_loadso.h>

#include <string>
#include <utility>

namespace brunner::platform
{
    std::expected<SharedLibrary, std::string> SharedLibrary::open(const std::filesystem::path& path)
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
        m_Handle(std::exchange(other.m_Handle, nullptr))
    {
    }

    SharedLibrary& SharedLibrary::operator=(SharedLibrary&& other) noexcept
    {
        if (this != &other)
        {
            if (m_Handle)
            {
                SDL_UnloadObject(static_cast<SDL_SharedObject*>(m_Handle));
            }
            m_Handle = std::exchange(other.m_Handle, nullptr);
        }
        return *this;
    }

    SharedLibrary::~SharedLibrary()
    {
        if (m_Handle)
        {
            SDL_UnloadObject(static_cast<SDL_SharedObject*>(m_Handle));
        }
    }

    void SharedLibrary::keep() noexcept
    {
        m_Handle = nullptr;
    }

    SharedLibrary::Address SharedLibrary::address(std::string_view name) const
    {
        const std::string symbol(name);
        return m_Handle ? SDL_LoadFunction(static_cast<SDL_SharedObject*>(m_Handle), symbol.c_str()) : nullptr;
    }

    std::string SharedLibrary::fileName(std::string_view stem)
    {
#ifdef _WIN32
        return std::string(stem) + ".dll";
#else
        return std::string(stem) + ".so";
#endif
    }

    std::string_view SharedLibrary::systemName() noexcept
    {
#ifdef _WIN32
        return "windows";
#else
        return "linux";
#endif
    }
}
