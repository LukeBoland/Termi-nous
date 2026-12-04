// A stand-in for DOSBox, for testing the DOSBox plugin where DOSBox isn't installed. It writes the arguments it was
// given and the folder it started in to the file named by TN_FAKE_DOSBOX_LOG, one per line, opens a window on the
// monitor named by TN_FAKE_DOSBOX_MONITOR (such as \\.\DISPLAY1), and writes "closed" when asked to close.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>

#include <string>

namespace {

std::wstring g_log;

std::wstring Env(const wchar_t* name) {
    wchar_t buf[1024];
    const DWORD n = GetEnvironmentVariableW(name, buf, 1024);
    return n > 0 && n < 1024 ? std::wstring(buf) : std::wstring();
}

void Log(const std::wstring& line) {
    if (g_log.empty()) return;
    HANDLE f = CreateFileW(g_log.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    const std::wstring text = line + L"\r\n";
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string utf8(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), utf8.data(), size, nullptr, nullptr);
    DWORD written = 0;
    WriteFile(f, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr);
    CloseHandle(f);
}

LRESULT CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_CLOSE) {
        Log(L"closed");
        DestroyWindow(hwnd);
        return 0;
    }
    if (msg == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    g_log = Env(L"TN_FAKE_DOSBOX_LOG");
    int argc = 0;
    if (LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc)) {
        for (int i = 1; i < argc; ++i) Log(L"arg:" + std::wstring(argv[i]));
        LocalFree(argv);
    }
    wchar_t cwd[MAX_PATH];
    GetCurrentDirectoryW(MAX_PATH, cwd);
    Log(L"cwd:" + std::wstring(cwd));

    // Only on the monitor it is told, so that a test doesn't put windows anywhere else.
    struct Find {
        std::wstring device;
        RECT area{};
        bool found = false;
    } find{Env(L"TN_FAKE_DOSBOX_MONITOR")};
    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR m, HDC, LPRECT, LPARAM l) -> BOOL {
            auto* f = reinterpret_cast<Find*>(l);
            MONITORINFOEXW mi{};
            mi.cbSize = sizeof(mi);
            if (GetMonitorInfoW(m, &mi) && f->device == mi.szDevice) {
                f->area = mi.rcWork;
                f->found = true;
            }
            return !f->found;
        },
        reinterpret_cast<LPARAM>(&find));
    if (!find.found) {
        Log(L"no such monitor");
        return 3;
    }
    WNDCLASSW wc{};
    wc.lpfnWndProc = Proc;
    wc.hInstance = instance;
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    wc.lpszClassName = L"TermiNousFakeDosBox";
    RegisterClassW(&wc);
    const int w = 640, h = 400;
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"Fake DOSBox", WS_OVERLAPPEDWINDOW,
                                find.area.left + (find.area.right - find.area.left - w) / 2,
                                find.area.top + (find.area.bottom - find.area.top - h) / 2, w, h, nullptr, nullptr,
                                instance, nullptr);
    ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    Log(L"window");
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}
