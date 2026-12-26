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
//   untitled  GetSettingsTab gives a tab with no title
//   refover   SaveSecret writes one byte past the ref buffer it is given
//   throw-load  Load throws
//   throw     everything but Load throws
//   dialog    a dialog of its own, whose Do It button throws (for live_errors_test.py)
//
// TN_PROBE_TAB, read on each GetSettingsTab call, chooses what the settings tab holds, so that the host side's
// handling of it (PluginManager::GetSettingsTab) can be checked:
//   (unset)   a well-formed tab: a title, subtitle, details, one item and one action
//   messy     the same, plus rows and actions with null or empty fields that the host has to leave out
//   none      GetSettingsTab answers without calling `provide`, so the host falls back to its own rows
//
// It is also a password manager with one save target, "probe-target": SaveSecret answers "probe:<title>" for it,
// refuses a title of "fail" with "probe refused", and answers -1 for any other target.
#include <windows.h>

#include <cstring>
#include <stdexcept>

#include "../include/TermiNousPlugin.h"
#include "../plugins/PluginKit.h"
#include "DialogKit.h"
#include "GuardedProc.h"

namespace {

const TnHostApi* g_host = nullptr;
char g_fault[16] = "";

bool Fault(const char* name) { return std::strcmp(g_fault, name) == 0; }

void ThrowIfAsked() {
    if (Fault("throw")) throw std::runtime_error("probe broke");
}

LRESULT CALLBACK ProbeWindowProc(HWND w, UINT m, WPARAM wp, LPARAM lp) { return DefWindowProcW(w, m, wp, lp); }

INT_PTR CALLBACK ThrowingDialogProc(HWND dialog, UINT m, WPARAM wp, LPARAM) {
    if (m != WM_COMMAND) return FALSE;
    if (LOWORD(wp) == IDOK) throw std::runtime_error("probe broke");
    if (LOWORD(wp) == IDCANCEL) EndDialog(dialog, 0);
    return TRUE;
}

void CALLBACK ShowThrowingDialog(HWND, UINT, UINT_PTR timer, DWORD) {
    KillTimer(nullptr, timer);
    tn::TemplateBuilder t(L"Probe Dialog", WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE, 0, 0, 120, 50);
    t.Add(tn::kButton, L"Do It", IDOK, BS_DEFPUSHBUTTON | WS_TABSTOP, 10, 20, 50, 14);
    DialogBoxIndirectParamW(tn::plugin::Module(), t.get(), tn::plugin::MainWindow(), tn::GuardedDialogProc<ThrowingDialogProc>, 0);
}

int Load(const TnHostApi* host, char*, size_t) {
    g_host = host;
    tn::plugin::Host() = host;
    if (!GetEnvironmentVariableA("TN_PROBE_FAULT", g_fault, sizeof(g_fault))) g_fault[0] = '\0';
    if (Fault("throw-load")) throw std::runtime_error("probe broke");
    if (Fault("leak")) {
        volatile char* lost = new char[100];
        lost[0] = 1;
    }
    if (Fault("dialog")) SetTimer(nullptr, 0, 500, ShowThrowingDialog);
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
    ThrowIfAsked();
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
    ThrowIfAsked();
    if (Fault("null")) {
        volatile size_t n = std::strlen(id);
        (void)n;
    }
    if (id && std::strcmp(id, "banner") == 0) tn::plugin::Banner("probe ran", 1000);
}

// One session, which has ended (with code 7) before this returns.
int OpenSession(const char* profileId, const char*, int, int, const TnSessionIo* io, TnSession* out, char*, size_t) {
    ThrowIfAsked();
    if (!profileId || std::strcmp(profileId, "ends") != 0 || !io || !out) return 0;
    out->self = nullptr;
    out->Close = [](void*) {};
    io->Exited(io->context, 7);
    return 1;
}

void Unload() {
    ThrowIfAsked();
    g_host = nullptr;
    tn::plugin::Host() = nullptr;
}

// Copies `text` into `out` (of `size` bytes), cut short to fit, always ending in a NUL; nothing if there's no room.
void CopyOut(const char* text, char* out, size_t size) {
    if (!out || !size) return;
    size_t n = text ? std::strlen(text) : 0;
    if (n >= size) n = size - 1;
    if (n) std::memcpy(out, text, n);
    out[n] = '\0';
}

void GetSettingsTab(void* context, void (*provide)(void* context, const TnSettingsTab* tab)) {
    if (!provide) return;
    ThrowIfAsked();
    char mode[16] = "";
    if (!GetEnvironmentVariableA("TN_PROBE_TAB", mode, sizeof(mode))) mode[0] = '\0';
    if (std::strcmp(mode, "none") == 0) return;
    if (Fault("untitled")) {
        const TnSettingsTab tab{"", "No title", nullptr, nullptr, 0, nullptr, 0};
        provide(context, &tab);
        return;
    }
    const bool messy = std::strcmp(mode, "messy") == 0;
    const TnSettingsItem items[] = {{"Host", "a"}, {nullptr, "no label"}, {"", "empty label"}, {"NullValue", nullptr}};
    const TnSettingsAction actions[] = {{"refresh", "Refresh"}, {"", "no id"}, {nullptr, "null id"},
                                        {"noLabel", ""}, {"nullLabel", nullptr}};
    const TnSettingsTab tab{"Probe Tab", "Probe subtitle", "Probe details",
                            items,       messy ? 4u : 1u,   actions,
                            messy ? 5u : 1u};
    provide(context, &tab);
}

int RunSettingsAction(const char* actionId, void*) {
    ThrowIfAsked();
    return actionId && std::strcmp(actionId, "refresh") == 0 ? 1 : 0;
}

void ListSaveTargets(void* context, void (*add)(void* context, const char* targetId, const char* label)) {
    ThrowIfAsked();
    if (add) add(context, "probe-target", "Probe Target");
}

int SaveSecret(const char* targetId, const char* title, const char*, const char*, void*, char* refOut,
               size_t refOutSize, char* error, size_t errorSize) {
    ThrowIfAsked();
    if (refOut && refOutSize && Fault("refover")) {
        std::memset(refOut, 'x', refOutSize + 1);
        return 0;
    }
    if (!targetId || std::strcmp(targetId, "probe-target") != 0) return -1;
    if (!title || !*title || std::strcmp(title, "fail") == 0) {
        CopyOut("probe refused", error, errorSize);
        return 0;
    }
    char ref[256] = "probe:";
    strncat_s(ref, sizeof(ref), title, _TRUNCATE);
    if (!refOut || refOutSize <= std::strlen(ref)) {
        CopyOut("the ref doesn't fit", error, errorSize);
        return 0;
    }
    CopyOut(ref, refOut, refOutSize);
    return 1;
}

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
    p.OpenSession = OpenSession;
    p.RunCommand = RunCommand;
    p.GetSettingsTab = GetSettingsTab;
    p.RunSettingsAction = RunSettingsAction;
    p.ListSaveTargets = ListSaveTargets;
    p.SaveSecret = SaveSecret;
    return p;
}

const TnPlugin kPlugin = MakePlugin();

}  // namespace

extern "C" TN_PLUGIN_EXPORT const TnPlugin* TnGetPlugin(void) { return &kPlugin; }
extern "C" TN_PLUGIN_EXPORT const TnHostApi* ProbeHost(void) { return g_host; }
