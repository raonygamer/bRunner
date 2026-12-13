#include <runner/platform/ThreadName.hpp>

#include <mutex>

namespace runner::platform
{
    namespace
    {
        /// Labels keyed by live OS thread ID, independent of inherited process names.
        struct Registry
        {
            std::mutex Mutex;    ///< Serializes registration, thread exit and profiler samples.
            ThreadLabels Labels; ///< Only threads which explicitly identified themselves.
        };

        /// @return Registry shared by the host and runtime in bRunnerCore.
        Registry& GetRegistry()
        {
            static Registry Roles;
            return Roles;
        }

        /// Removes the current role before the OS can recycle its thread ID.
        struct Registration
        {
            std::uint32_t ID = GetNativeThreadID(); ///< ID used by the process counters.

            /// Releases the label at thread exit.
            ~Registration()
            {
                Registry& registry = GetRegistry();
                std::scoped_lock lock(registry.Mutex);
                registry.Labels.erase(ID);
            }
        };
    }

    void IdentifyThisThread(std::string_view name)
    {
        Registry& registry = GetRegistry();
        thread_local Registration RegisteredThread;
        std::scoped_lock lock(registry.Mutex);
        registry.Labels[RegisteredThread.ID] = name;
    }

    ThreadLabels GetThreadLabels()
    {
        Registry& registry = GetRegistry();
        std::scoped_lock lock(registry.Mutex);
        return registry.Labels;
    }
}
