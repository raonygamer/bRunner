#include "Check.hpp"

#include <runner/ModLibrary.hpp>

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
    }
}
