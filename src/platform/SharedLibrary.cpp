#include <runner/platform/SharedLibrary.hpp>

#include <runner/platform/LibraryLifetime.hpp>

#ifdef __ANDROID__
#include <runner/platform/android/PackageLibrary.hpp>
#endif

#include <mutex>
#include <utility>
#include <vector>

/// Transfers library ownership across platforms. Opening, lookup and closing use the host implementations in
/// posix/ and windows/.
namespace runner::platform
{
    namespace
    {
        std::mutex Mutex;                ///< Protects unloads posted by mod worker threads.
        std::vector<SharedLibrary> Kept; ///< Archived modules whose hooks can outlive runtime shutdown.
    }

    void ReleasePackages()
    {
        std::vector<SharedLibrary> packages;
        {
            const std::lock_guard lock(Mutex);
            packages.swap(Kept);
        }
        // Drop the runtime last. It was registered before calling any mod.
        while (!packages.empty())
            packages.pop_back();
    }

    std::expected<SharedLibrary, std::string> SharedLibrary::OpenPackage(const package::Path& file)
    {
        if (!file.IsArchived())
            return Open(file.GetPath());
        try
        {
#ifdef __ANDROID__
            if (const auto range = file.GetRange())
            {
                if (void* loaded = OpenRange(*range, file.GetName()))
                    return SharedLibrary(loaded, file.GetName());
            }
#endif
            auto native = std::make_shared<NativeFile>(file, NativeFile::Kind::Library);
            auto library = Open(native->GetPath());
            if (library)
                library->backing = std::move(native);
            return library;
        }
        catch (const std::exception& error)
        {
            return std::unexpected(error.what());
        }
    }

    SharedLibrary::SharedLibrary(SharedLibrary&& other) noexcept :
        backing(std::move(other.backing)),
        handle(std::exchange(other.handle, nullptr)),
        path(std::move(other.path))
    {
    }

    SharedLibrary& SharedLibrary::operator=(SharedLibrary&& other) noexcept
    {
        if (this != &other)
        {
            Close();
            backing = std::move(other.backing);
            handle = std::exchange(other.handle, nullptr);
            path = std::move(other.path);
        }
        return *this;
    }

    SharedLibrary::~SharedLibrary()
    {
        Close();
    }

    void SharedLibrary::Keep() noexcept
    {
        if (backing && handle)
        {
            const std::lock_guard lock(Mutex);
            Kept.push_back(std::move(*this));
        }
        handle = nullptr;
    }
}
