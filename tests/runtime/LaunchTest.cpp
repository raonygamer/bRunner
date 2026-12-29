#include <runner/Run.hpp>
#include <runner/platform/Paths.hpp>
#include <runner/runtime/Runtime.hpp>
#include <runner/tests/Suite.hpp>

#include "../package/Fixture.hpp"
#include "TemporaryDirectory.hpp"
#include "TitleImage.hpp"

#include <array>
#include <cstdlib>
#include <fstream>
#include <string>

namespace runner::tests
{
    namespace
    {
        /// Launches an independent runtime against a synthetic XBE in an isolated process.
        ///
        /// @return Zero on successful rejection, cancellation and handoff.
        int LaunchTest(int, char**)
        {
            bkrnl::tests::TemporaryDirectory storage;
            const auto directory = platform::GetExecutableDirectory() / "runtime";
            auto missing = runtime::Runtime::Open(storage.GetPath());
            RUNNER_CHECK(!missing && missing.error().contains("No compatible runtime"));
            static std::string Diagnostic;
            auto run = [&](const std::filesystem::path& root, std::string option)
            {
                Diagnostic.clear();
                std::string program = "brunner";
                std::string mods = "--mods=" + root.string();
                std::string disk = "--hdd=" + storage.GetPath().string();
                std::array arguments{ program.data(), mods.data(), disk.data(), option.data(), static_cast<char*>(nullptr) };
                return runner::Run(4, arguments.data(), [](const char* message)
                {
                    Diagnostic += message;
                });
            };
            RUNNER_CHECK(run(storage.GetPath(), "--cancel") == EXIT_FAILURE);
            RUNNER_CHECK(Diagnostic == missing.error());
            RUNNER_CHECK(run(directory, "--invalid") == EXIT_FAILURE);
            RUNNER_CHECK(Diagnostic == "unknown runtime option");
            RUNNER_CHECK(run(directory, "--cancel") == EXIT_SUCCESS);
            RUNNER_CHECK(Diagnostic.empty());
            constexpr std::array<std::uint8_t, 1> Return{ 0xC3 };
            auto image = bkrnl::tests::TitleImage::Build(Return, {});
            {
                std::ofstream file(storage.GetPath() / "test.xbe", std::ios::binary);
                file.write(reinterpret_cast<const char*>(image.data()), static_cast<std::streamsize>(image.size()));
                RUNNER_CHECK(file);
            }
            const auto installed = storage.GetPath() / "mods";
            const auto example = directory / "bundled/example";
            std::filesystem::create_directories(installed / "bundled");
            const auto read = [](const std::filesystem::path& file)
            {
                std::ifstream input(file, std::ios::binary);
                return std::string(std::istreambuf_iterator<char>(input), {});
            };
            const auto filename = runtime::RuntimePackage::Find(directory).back().Library.GetName();
            const auto manifest = read(example / "mod.json");
            const auto library = read(example / filename);
            const auto name = filename.string();
            const auto archive = fixture::Zip({ { "mod.json", manifest }, { name.c_str(), library } }, 6);
            const auto bundled = installed / "bundled/example.bpack";
            fixture::Write(bundled, fixture::Zip({ { "example.bmod", archive } }, 0));
            fixture::Write(installed / "bad.bmod", "broken archive");
            fixture::Write(installed / "rejected.bmod", archive);
            RUNNER_CHECK(run(installed, "--cancel") == EXIT_SUCCESS);
            RUNNER_CHECK(Diagnostic.empty());
            RUNNER_CHECK(run(installed, "--select-test-image") == 37);
            RUNNER_CHECK(std::filesystem::is_regular_file(bundled));
            RUNNER_CHECK(std::distance(std::filesystem::recursive_directory_iterator(installed), std::filesystem::recursive_directory_iterator()) == 4);
            RUNNER_CHECK(Diagnostic.empty());
            return EXIT_SUCCESS;
        }

        const Suite Runtime("brunner-runtime", LaunchTest, {}, Isolation::Process);
    }
}
