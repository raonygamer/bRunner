#include <runner/Run.hpp>

#include <string>
#include <windows.h>

namespace
{
    /// Shows errors to users launching the windowed program from Explorer.
    ///
    /// @param message Startup diagnostic in UTF-8.
    void ShowStartupError(const char* message)
    {
        const HANDLE output = GetStdHandle(STD_ERROR_HANDLE);
        if (output && output != INVALID_HANDLE_VALUE && GetFileType(output) != FILE_TYPE_UNKNOWN)
        {
            return;
        }
        const int size = MultiByteToWideChar(CP_UTF8, 0, message, -1, nullptr, 0);
        std::wstring wide(size, L'\0');
        if (size && MultiByteToWideChar(CP_UTF8, 0, message, -1, wide.data(), size))
        {
            MessageBoxW(nullptr, wide.c_str(), L"bRunner", MB_OK | MB_ICONERROR);
        }
    }
}

int main(int argc, char** argv)
{
    return runner::Run(argc, argv, ShowStartupError);
}
