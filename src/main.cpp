#include "AppWindow.h"
#include <objbase.h>

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int nCmdShow) {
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
