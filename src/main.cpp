#include "AppWindow.h"
#include "Autostart.h"
#include "ShellIntegration.h"
#include "Utf.h"
#include "Elevated.h"
#include "ErrorLog.h"
#include "HelpWindow.h"
#include "SettingsDialog.h"
#include <objbase.h>

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int nCmdShow) {
    // DLLs come from Termi-nous's own folder and Windows', never the current one or the PATH.
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    // Ctrl+C handled as usual by the programs in its sessions, which inherit this from it. Started by a program that
    // ignores Ctrl+C (some launchers and task runners do), it would ignore it too, and pass that on: Ctrl+C would then
    // do nothing in Python's prompt and other console programs.
    SetConsoleCtrlHandler(nullptr, FALSE);
    tn::OpenHelpWith() = [](const tn::HelpAt& help) { tn::ShowHelpWindow(help.file ? help.file : "termi-nous", help.section); };
    int argc = 0;
    bool atLogin = false;
    tn::LaunchRequest request;
    if (LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc)) {
        if (argc >= 2 && wcscmp(argv[1], L"--elevated-host") == 0) {
            return argc == 5 || argc == 6
                       ? tn::RunElevatedHost(argv[2], argv[3], wcstoul(argv[4], nullptr, 10), argc == 6 ? argv[5] : L"")
                       : 2;
        }
        // Started by ssh, for the SSH plugin's tunnels or files sidebar, to ask for a password.
        if (GetEnvironmentVariableW(L"TERMINOUS_ASKPASS", nullptr, 0) > 0) {
            const std::wstring prompt = argc >= 2 ? argv[1] : L"";
            LocalFree(argv);
            return tn::RunAskPass(prompt);
        }
        atLogin = argc >= 2 && wcscmp(argv[1], tn::kAtLoginArg) == 0;
        std::vector<std::string> words;
        for (int i = 0; i < argc; ++i) words.push_back(tn::WideToUtf8(argv[i]));
        request = tn::ParseLaunchArgs(words);
        LocalFree(argv);
    }

    // Windows looks for a program named without its folder (cmd.exe, wsl.exe, docker) in the current folder before the
    // PATH: one planted in the folder Termi-nous was started in would run instead. So it moves out of that folder.
    {
        std::wstring folder(32768, L'\0');
        const DWORD n = GetCurrentDirectoryW(static_cast<DWORD>(folder.size()), folder.data());
        folder.resize(n < folder.size() ? n : 0);
        tn::LaunchFolder() = folder;
        if (!request.dir.empty() && request.dir[0] != '/') {  // given relative to it
            std::wstring full(32768, L'\0');
            const DWORD m = GetFullPathNameW(tn::Utf8ToWide(request.dir).c_str(), static_cast<DWORD>(full.size()), full.data(), nullptr);
            if (m > 0 && m < full.size()) request.dir = tn::WideToUtf8(full.substr(0, m));
        }
        wchar_t system[MAX_PATH] = {};
        if (GetSystemDirectoryW(system, MAX_PATH)) SetCurrentDirectoryW(system);
        SetSearchPathMode(BASE_SEARCH_PATH_ENABLE_SAFE_SEARCHMODE | BASE_SEARCH_PATH_PERMANENT);
    }

    // Not in the elevated helper above, which must not write where a program without its rights could have put a link.
    tn::LogCrashes();

    // One Termi-nous at a time: two would fight over the hotkeys and over settings.json. Starting it again shows the
    // one that is running instead. (The elevated helper and the password box above are parts of it, not copies.)
    HANDLE instance = CreateMutexW(nullptr, TRUE, L"Local\\Termi-nous.SingleInstance");
    if (instance && GetLastError() == ERROR_ALREADY_EXISTS) {
        for (int i = 0; i < 50; ++i) {  // it may still be making its window
            if (HWND running = FindWindowW(L"TermiNousWindowClass", nullptr)) {
                DWORD pid = 0;
                GetWindowThreadProcessId(running, &pid);
                AllowSetForegroundWindow(pid);
                if (request.empty()) {
                    PostMessageW(running, RegisterWindowMessageW(tn::kShowRunningInstance), 0, 0);
                } else {
                    // The session asked for, opened by the copy that runs.
                    const std::string text = tn::EncodeLaunchRequest(request);
                    COPYDATASTRUCT data{tn::kLaunchCopyDataId, static_cast<DWORD>(text.size()),
                                        const_cast<char*>(text.data())};
                    DWORD_PTR result = 0;
                    SendMessageTimeoutW(running, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&data), SMTO_ABORTIFHUNG,
                                        5000, &result);
                }
                break;
            }
            Sleep(100);
        }
        CloseHandle(instance);
        return 0;
    }

    OleInitialize(nullptr);  // COM, and dragging files out of plugins' windows

    int exitCode = 0;
    {
        tn::AppWindow app;
        bool made = false;
        std::string why;
        tn::Guarded("Starting Termi-nous", [&] {
            made = app.Create(hInstance, nCmdShow, atLogin, request);
            if (!made) why = tn::WideToUtf8(tn::LastErrorMessage());
        }, &why);
        if (made) {
            exitCode = app.MessageLoop();
        } else {
            tn::LogError("Starting Termi-nous: its window couldn't be made", why);
            tn::ErrorBox(nullptr, (L"Termi-nous couldn't start, because its window couldn't be made.\n\n" + tn::Utf8ToWide(why) +
                                  L"\n\nUpdating the graphics driver, or restarting Windows, can help. The error log is\n" +
                                  tn::ErrorLogPath()), tn::kHelpTrouble, L"Termi-nous", MB_ICONERROR);
            exitCode = 1;
        }
    }

    OleUninitialize();
    if (instance) CloseHandle(instance);  // another can start now
    return exitCode;
}
