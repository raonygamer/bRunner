#include <runner/platform/android/PackageLibrary.hpp>

#include <android/dlext.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <unistd.h>

namespace runner::platform
{
    void* OpenRange(const package::Range& range, const std::filesystem::path& name)
    {
        const long page = sysconf(_SC_PAGESIZE);
        if (page <= 0 || range.Offset % static_cast<std::uint64_t>(page))
            return nullptr;
        const int file = open(range.File.c_str(), O_RDONLY | O_CLOEXEC);
        if (file < 0)
            return nullptr;
        android_dlextinfo options = {};
        options.flags = ANDROID_DLEXT_USE_LIBRARY_FD | ANDROID_DLEXT_USE_LIBRARY_FD_OFFSET;
        options.library_fd = file;
        options.library_fd_offset = static_cast<off64_t>(range.Offset);
        void* loaded = android_dlopen_ext(name.c_str(), RTLD_NOW | RTLD_LOCAL, &options);
        close(file);
        return loaded;
    }
}
