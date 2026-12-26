#include "../Process.hpp"

#include <cstdio>
#include <filesystem>
#include <print>
#include <string>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

namespace runner::tests
{
    int RunIsolated(const char*, const char* suite)
    {
        std::wstring path(32768, L'\0');
        const auto size = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (size == 0 || size == path.size())
            return 1;
        path.resize(size);
        std::wstring command = L"\"" + path + L"\" --suite \"" + std::filesystem::path(suite).wstring() + L"\"";
        STARTUPINFOW startup{ .cb = sizeof(STARTUPINFOW) };
        PROCESS_INFORMATION process{};
        if (!CreateProcessW(path.c_str(), command.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startup, &process))
        {
            std::println(stderr, "Cannot start {}: Windows error {}", suite, GetLastError());
            return 1;
        }
        CloseHandle(process.hThread);
        DWORD result = 1;
        if (WaitForSingleObject(process.hProcess, INFINITE) == WAIT_OBJECT_0)
            GetExitCodeProcess(process.hProcess, &result);
        CloseHandle(process.hProcess);
        return static_cast<int>(result);
    }
}
