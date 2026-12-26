#include <runner/Run.hpp>
#include <runner/platform/Paths.hpp>
#include <runner/runtime/Runtime.hpp>
#include <runner/tests/Suite.hpp>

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
            RUNNER_CHECK(run(directory, "--select-test-image") == 37);
            RUNNER_CHECK(Diagnostic.empty());
            return EXIT_SUCCESS;
        }

        const Suite Runtime("brunner-runtime", LaunchTest, {}, Isolation::Process);
    }
}
