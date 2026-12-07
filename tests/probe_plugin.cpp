// A plugin that does nothing but keep the host API it is given, for plugin_contract_tests.cpp to call Termi-nous's
// side of the plugin API (PluginManager) with null pointers and small buffers.
//
// With TN_PROBE_FAULT set it breaks the plugin rules on purpose, so that plugin_contract_tests --self-test can show
// that each of its checks catches what it is there for:
//   overrun   CanUnload writes one byte past the buffer it is given
//   no-nul    CanUnload fills the buffer without ending it in a NUL
//   leak      Load allocates memory it never frees
//   handle    Load opens an event it never closes
//   window    Load makes a window that Unload leaves behind
//   thread    Load starts a thread that Unload leaves running
//   null      RunCommand reads the string it is given without checking for NULL
#include <windows.h>

#include <cstring>

#include "../include/TermiNousPlugin.h"

namespace {

const TnHostApi* g_host = nullptr;
char g_fault[16] = "";

bool Fault(const char* name) { return std::strcmp(g_fault, name) == 0; }

LRESULT CALLBACK ProbeWindowProc(HWND w, UINT m, WPARAM wp, LPARAM lp) { return DefWindowProcW(w, m, wp, lp); }

int Load(const TnHostApi* host, char*, size_t) {
    g_host = host;
    if (!GetEnvironmentVariableA("TN_PROBE_FAULT", g_fault, sizeof(g_fault))) g_fault[0] = '\0';
    if (Fault("leak")) {
        volatile char* lost = new char[100];
        lost[0] = 1;
    }
    if (Fault("handle")) (void)CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (Fault("window")) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = ProbeWindowProc;
        wc.hInstance = GetModuleHandleW(L"probe.dll");
        wc.lpszClassName = L"TnProbeWindow";
        RegisterClassW(&wc);
        (void)CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    }
    if (Fault("thread")) {
        // Windows' own Sleep as the thread, so that what is left running has no code in this DLL once it is gone.
        HANDLE t = CreateThread(nullptr, 0, reinterpret_cast<LPTHREAD_START_ROUTINE>(&Sleep),
                                reinterpret_cast<void*>(static_cast<uintptr_t>(INFINITE)), 0, nullptr);
        if (t) CloseHandle(t);
    }
    return 1;
}

int CanUnload(char* why, size_t size) {
    if (why && size && Fault("overrun")) {
        std::memset(why, 'x', size + 1);
        return 1;
    }
    if (why && size && Fault("no-nul")) {
        std::memset(why, 'x', size);
        return 1;
    }
    if (why && size) why[0] = '\0';
    return 1;
}

void RunCommand(const char* id) {
    if (Fault("null")) {
        volatile size_t n = std::strlen(id);
        (void)n;
    }
}

void Unload() { g_host = nullptr; }

TnPlugin MakePlugin() {
    TnPlugin p{};
    p.apiVersion = TN_PLUGIN_API_VERSION;
    p.id = "probe";
    p.name = "Probe";
    p.description = "Keeps the host API, for tests.";
    p.version = "1.0";
    p.Load = Load;
    p.CanUnload = CanUnload;
    p.Unload = Unload;
    p.RunCommand = RunCommand;
    return p;
}

const TnPlugin kPlugin = MakePlugin();

}  // namespace

extern "C" TN_PLUGIN_EXPORT const TnPlugin* TnGetPlugin(void) { return &kPlugin; }
extern "C" TN_PLUGIN_EXPORT const TnHostApi* ProbeHost(void) { return g_host; }
