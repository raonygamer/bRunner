#include <runner/Disc.hpp>
#include <runner/RuntimeModule.hpp>
#include <runner/runtime/RuntimePackage.hpp>

#include <bjit/guest/Machine.hpp>
#include <bkrnl/Kernel.hpp>

#include <memory>

namespace
{
    /// A separate runtime, with no BLACK symbols, window, or renderer.
    class TestRuntime final : public runner::RuntimeSession
    {
    public:
        std::expected<bool, std::string> Prepare(runner::Launch& launch) override
        {
            if (launch.RuntimeArguments.size() != 1 || launch.GameGiven)
            {
                return std::unexpected("expected a single runtime option");
            }
            if (launch.RuntimeArguments.front() == "--cancel")
            {
                return false;
            }
            if (launch.RuntimeArguments.front() != "--select-test-image")
            {
                return std::unexpected("unknown runtime option");
            }
            launch.Options.Game = launch.Options.HardDisk / "test.xbe";
            launch.Options.Widescreen = false;
            return true;
        }

        int Run(runner::Context& context) override
        {
            const auto& launch = context.Startup;
            if (!launch.Package.Bundled || launch.Package.ID != "test" || launch.Options.Widescreen || launch.Arguments.size() != 4 ||
                launch.RunnerVersion.empty() || launch.KernelVersion.empty() || launch.JITVersion.empty() || launch.Architecture.empty() ||
                launch.System.empty() || !context.Log || !context.Logs || !context.Disc || !context.Disc->Contains("TEST.XBE") ||
                !context.Machine || !context.Machine->GetExecutable() || !context.Kernel)
            {
                return 2;
            }
            // Only a runtime may enter the title. Start fails if the bootstrap has already entered it.
            if (!context.Kernel->Start())
            {
                return 3;
            }
            auto stop = context.Machine->WaitForStop();
            if (!stop || (stop->Reason != bjit::guest::StopReason::ThreadExit && stop->Reason != bjit::guest::StopReason::Terminated))
            {
                return 4;
            }
            return 37;
        }
    };

    /// @param directory Folder containing the runtime.
    /// @return A session for the selected package.
    std::expected<std::unique_ptr<runner::RuntimeSession>, std::string> Create(const runner::package::Path& directory)
    {
        if (directory.GetName() != "example" && directory.GetName() != "example.bmod")
        {
            return std::unexpected("unusable external copy");
        }
        return std::make_unique<TestRuntime>();
    }

    /// Interface of the test fixture.
    constexpr runner::RuntimeModule Module{ runner::RuntimeABIVersion, sizeof(runner::RuntimeModule), runner::Context::CurrentVersion, nullptr, &Create };
}

/// @param version ABI requested by bRunner.
/// @return Runtime callbacks for supported versions.
extern "C"
#if defined(_WIN32)
    __declspec(dllexport)
#else
    __attribute__((visibility("default")))
#endif
    const runner::RuntimeModule* RunnerQueryRuntime(std::uint32_t version)
{
    return version == Module.Version ? &Module : nullptr;
}
