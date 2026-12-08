#include "platform/Restart.hpp"

#include "Log.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace runner::platform
{
    namespace
    {
        // Names the event a waiting process gives its child, to be set as the child restarts.
        constexpr wchar_t RestartEvent[] = L"RUNNER_RESTART_EVENT";

        // Tells the process waiting for this one, if any, to start the next run.
        bool tellWaiting()
        {
            wchar_t name[128] = {};
            const DWORD size = GetEnvironmentVariableW(RestartEvent, name, static_cast<DWORD>(std::size(name)));
            if (size == 0 || size >= std::size(name))
            {
                return false;
            }
            const HANDLE event = OpenEventW(EVENT_MODIFY_STATE, FALSE, name);
            if (!event)
            {
                return false;
            }
            const bool set = SetEvent(event) != 0;
            CloseHandle(event);
            return set;
        }

        // Runs the next runs as children, for as long as each ends by restarting.
        int waitForRuns()
        {
            std::vector<wchar_t> executable(32768);
            const DWORD length = GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size()));
            if (length == 0 || length >= executable.size())
            {
                return EXIT_FAILURE;
            }
            const std::wstring name = L"Local\\bRunnerRestart-" + std::to_wstring(GetCurrentProcessId());
            const HANDLE event = CreateEventW(nullptr, FALSE, FALSE, name.c_str());
            if (!event || !SetEnvironmentVariableW(RestartEvent, name.c_str()))
            {
                if (event)
                {
                    CloseHandle(event);
                }
                return EXIT_FAILURE;
            }
            DWORD status = EXIT_FAILURE;
            do
            {
                STARTUPINFOW startup = {};
                startup.cb = sizeof(startup);
                PROCESS_INFORMATION run = {};
                std::wstring command = GetCommandLineW();
                if (!CreateProcessW(executable.data(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &run))
                {
                    logLine("bRunner: restart failed: Windows error {}", GetLastError());
                    status = EXIT_FAILURE;
                    break;
                }
                CloseHandle(run.hThread);
                WaitForSingleObject(run.hProcess, INFINITE);
                GetExitCodeProcess(run.hProcess, &status);
                CloseHandle(run.hProcess);
            }
            while (status == EXIT_SUCCESS && WaitForSingleObject(event, 0) == WAIT_OBJECT_0);
            CloseHandle(event);
            return static_cast<int>(status);
        }
    }

    int restart([[maybe_unused]] int argc, [[maybe_unused]] char** argv)
    {
        std::fflush(nullptr);
        if (tellWaiting())
        {
            return EXIT_SUCCESS;
        }
        return waitForRuns();
    }
}
