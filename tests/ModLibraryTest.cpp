#include "Check.hpp"

#include <runner/ModLibrary.hpp>
#include <runner/platform/SharedLibrary.hpp>
#include <runner/runtime/RuntimePackage.hpp>

#include <nlohmann/json.hpp>

#include <chrono>
#include <fstream>

namespace runner::tests
{
    namespace
    {
        /// Legacy packages and the three release ABIs must remain distinct.
        const TestCase LibraryPaths("Mod libraries use exactly their platform directory or a legacy name", []
        {
            RUNNER_CHECK(IsModLibrary("linux", "libbFoundry.so"));
            RUNNER_CHECK(IsModLibrary("windows", "lib/windows/amd64/bFoundry.dll"));
            RUNNER_CHECK(IsModLibrary("linux", "lib/linux/amd64/libbFoundry.so"));
            RUNNER_CHECK(IsModLibrary("android", "lib/android/aarch64/libbFoundry.so"));
            RUNNER_CHECK(IsModLibrary("linux-aarch64", "lib/linux/aarch64/libbFoundry.so"));
            RUNNER_CHECK(!IsModLibrary("android", "lib/linux/amd64/libbFoundry.so"));
            RUNNER_CHECK(!IsModLibrary("linux", "lib/linux/amd64/../outside.so"));
            RUNNER_CHECK(!IsModLibrary("linux", "lib/linux/amd64/"));
            RUNNER_CHECK(!IsModLibrary("windows", "lib/windows/amd64/..\\evil.dll"));
            RUNNER_CHECK(!IsModLibrary("windows", "C:evil.dll"));
            RUNNER_CHECK(!IsModLibrary("linux", std::string_view("x\0y", 3)));
        });

        /// Old preferences must not hide an upgraded runtime or prevent fallback to a bundled copy.
        const TestCase RuntimeOrder("Newest runtime wins with external copies first on ties", []
        {
            namespace fs = std::filesystem;
            const auto mods = fs::temp_directory_path() / ("brunner-runtime-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
            if (!fs::create_directory(mods))
            {
                RUNNER_CHECK(false);
                return;
            }
            const std::string system(platform::SharedLibrary::GetSystemName());
            const auto install = [&](const fs::path& folder, const char* version)
            {
                fs::create_directories(folder);
                std::ofstream(folder / "runtime.so").put('x');
                std::ofstream(folder / "mod.json") << nlohmann::json{
                    { "id", "example" }, { "uuid", "sample" }, { "version", version }, { "is_runtime", true }, { "executables", { { system, "runtime.so" } } }
                };
            };
            std::ofstream(mods / "enabled.json") << R"({"versions":{"sample":"1.0.9"}})";
            install(mods / "old", "1.0.9");
            install(mods / "bundled/current", "1.0.10");
            install(mods / "external", "1.0.10");
            install(mods / "new", "1.0.11");
            fs::create_directory(mods / "broken");
            std::ofstream(mods / "broken/mod.json") << R"({"is_runtime":"yes"})";
            const auto found = runtime::RuntimePackage::Find(mods);
            RUNNER_CHECK(found.size() == 4);
            if (found.size() == 4)
            {
                RUNNER_CHECK(found[0].Directory == mods / "new");
                RUNNER_CHECK(found[1].Directory == mods / "external");
                RUNNER_CHECK(found[2].Bundled);
                RUNNER_CHECK(found[3].Directory == mods / "old");
            }
            fs::remove_all(mods);
        });
    }
}
