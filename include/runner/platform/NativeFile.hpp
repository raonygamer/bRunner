#pragma once

#include <runner/package/Path.hpp>

namespace runner::platform
{
    /// Adapts immutable content to an API which can only accept a native filename.
    /// Keep the object alive while the consumer uses the file or its siblings.
    class RUNNER_API NativeFile
    {
    public:
        /// Filename requirements of the native consumer.
        enum class Kind
        {
            Asset,        ///< Data file that can be opened or mapped by name.
            Library,      ///< A module that may link adjacent native libraries.
            NamedAsset,   ///< A data file whose consumer requires a canonical filename.
            NamedLibrary, ///< A module that resolves its own canonical path to discover plug-ins.
        };

        /// @param source Package entry to expose to the platform.
        /// @param kind Whether the loader or library needs sibling filenames.
        /// @throws std::runtime_error if the entry cannot be made available.
        explicit NativeFile(const package::Path& source, Kind kind = Kind::Asset);
        /// @return Absolute filename valid until the last copy is released.
        const std::filesystem::path& GetPath() const noexcept;

    private:
        /// Platform-specific lifetime for anonymous files or a temporary directory.
        struct Storage;
        std::shared_ptr<Storage> storage; ///< Empty for a loose file.
        std::filesystem::path path;       ///< Name handed to the system loader.
    };
}
