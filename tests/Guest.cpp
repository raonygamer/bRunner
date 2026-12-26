#include <runner/tests/Suite.hpp>

#include <bjit/tests/Suite.hpp>
#include <bkrnl/tests/Suite.hpp>

#include <vector>

namespace runner::tests
{
    namespace
    {
        /// Adds suite-specific flags before any user-provided selection such as --only.
        ///
        /// @tparam Entry Standalone library test driver.
        /// @tparam Based Force based guest addressing.
        /// @tparam Magnum Enable optimization at translation time.
        /// @param argc Original argument count.
        /// @param argv Driver name and requested options.
        /// @return Library suite result.
        template <auto Entry, bool Based, bool Magnum = false>
        int Run(int argc, char** argv)
        {
            char based[] = "--based";
            char magnum[] = "--magnum";
            std::vector<char*> arguments{ argv[0] };
            if constexpr (Based)
                arguments.push_back(based);
            if constexpr (Magnum)
                arguments.push_back(magnum);
            arguments.insert(arguments.end(), argv + 1, argv + argc);
            arguments.push_back(nullptr);
            return Entry(static_cast<int>(arguments.size() - 1), arguments.data());
        }

        const Suite CPU("bjit", bjit::tests::Run, {}, Isolation::Process);
        const Suite CPUBased("bjit-based", Run<bjit::tests::Run, true>, {}, Isolation::Process);
        const Suite CPUMagnum("bjit-magnum", Run<bjit::tests::Run, false, true>, {}, Isolation::Process);
        const Suite CPUMagnumBased("bjit-magnum-based", Run<bjit::tests::Run, true, true>, {}, Isolation::Process);
        const Suite Kernel("bkrnl", bkrnl::tests::Run, {}, Isolation::Process);
        const Suite KernelBased("bkrnl-based", Run<bkrnl::tests::Run, true>, {}, Isolation::Process);
    }
}
