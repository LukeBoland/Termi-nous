#include "AppWindow.h"
#include "Elevated.h"
#include <objbase.h>

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int nCmdShow) {
    int argc = 0;
    if (LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc)) {
        if (argc >= 2 && wcscmp(argv[1], L"--elevated-host") == 0) {
            return argc == 5 ? tn::RunElevatedHost(argv[2], argv[3], wcstoul(argv[4], nullptr, 10)) : 2;
        }
        LocalFree(argv);
    }
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    int exitCode = 0;
    {
        tn::AppWindow app;
        if (app.Create(hInstance, nCmdShow)) {
            exitCode = app.MessageLoop();
        } else {
            MessageBoxW(nullptr, L"Failed to initialize Termi-nous application window.", L"Termi-nous", MB_ICONERROR);
            exitCode = 1;
        }
    }

    CoUninitialize();
    return exitCode;
}
