#include "AppWindow.h"
#include "Autostart.h"
#include "Elevated.h"
#include "SettingsDialog.h"
#include <objbase.h>

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int nCmdShow) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    int argc = 0;
    bool atLogin = false;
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
        LocalFree(argv);
    }

    // One Termi-nous at a time: two would fight over the hotkeys and over settings.json. Starting it again shows the
    // one that is running instead. (The elevated helper and the password box above are parts of it, not copies.)
    HANDLE instance = CreateMutexW(nullptr, TRUE, L"Local\\Termi-nous.SingleInstance");
    if (instance && GetLastError() == ERROR_ALREADY_EXISTS) {
        for (int i = 0; i < 50; ++i) {  // it may still be making its window
            if (HWND running = FindWindowW(L"TermiNousWindowClass", nullptr)) {
                DWORD pid = 0;
                GetWindowThreadProcessId(running, &pid);
                AllowSetForegroundWindow(pid);
                PostMessageW(running, RegisterWindowMessageW(tn::kShowRunningInstance), 0, 0);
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
        if (app.Create(hInstance, nCmdShow, atLogin)) {
            exitCode = app.MessageLoop();
        } else {
            MessageBoxW(nullptr, L"Failed to initialize Termi-nous application window.", L"Termi-nous", MB_ICONERROR);
            exitCode = 1;
        }
    }

    OleUninitialize();
    if (instance) CloseHandle(instance);  // another can start now
    return exitCode;
}
