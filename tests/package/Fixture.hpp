#pragma once

#include "../Check.hpp"

#include <miniz.h>

#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <utility>

namespace runner::tests::fixture
{
    /// Constructs a test ZIP in memory, retaining exact bytes for corruption checks.
    /// @param files Ordered member names and payloads.
    /// @param compression Store or deflate each member.
    /// @return Complete ZIP including the central directory.
    inline std::string Zip(std::initializer_list<std::pair<const char*, std::string_view>> files, int compression)
    {
        mz_zip_archive writer = {};
        if (!mz_zip_writer_init_heap(&writer, 0, 0))
            throw std::runtime_error("Cannot initialize test ZIP");
        for (const auto& [name, contents] : files)
        {
            if (!mz_zip_writer_add_mem(&writer, name, contents.data(), contents.size(), compression))
            {
                mz_zip_writer_end(&writer);
                throw std::runtime_error("Cannot write test member");
            }
        }
        void* data = nullptr;
        std::size_t size = 0;
        if (!mz_zip_writer_finalize_heap_archive(&writer, &data, &size))
        {
            mz_zip_writer_end(&writer);
            throw std::runtime_error("Cannot finalize test ZIP");
        }
        mz_zip_writer_end(&writer);
        const std::string result(static_cast<char*>(data), size);
        mz_free(data);
        return result;
    }

    /// @param path New file in the test directory.
    /// @param bytes Contents to write unchanged.
    inline void Write(const std::filesystem::path& path, const std::string& bytes)
    {
        std::ofstream file(path, std::ios::binary);
        file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        RUNNER_CHECK(file);
    }

}
