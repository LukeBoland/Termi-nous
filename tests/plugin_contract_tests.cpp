// Contract tests of the plugin API (include/TermiNousPlugin.h), both sides, with null pointers, tiny buffers and
// unknown ids, and for leaks:
//
//   - every plugin DLL in the plugins folder, loaded against a stand-in host (which holds no settings, so nothing of
//     the user's is read or started): every function it has called with NULL for each string and buffer, with error
//     buffers of 0, 1 and 2 bytes that have guard bytes after them (nothing may be written past the size given, and
//     what is written must end in a NUL), and with ids it doesn't have; what it lists checked for missing fields;
//     then unloaded, and the whole loaded and unloaded again many times: windows, threads, handles, GDI and USER
//     objects, and (in a Debug build) the CRT heap must come back to where they were;
//   - Termi-nous's own side (PluginManager), through a probe plugin that keeps the host API it is given: every host
//     function called with NULL pointers, unknown ids and guarded buffers. Settings are never written: SetSetting is
//     only given what it must refuse.
//
// Built with AddressSanitizer (the windows-x64-asan preset), anything read or written out of bounds, or after it is
// freed, stops the program with a report.
//
//   plugin_contract_tests [plugins folder]
#include <windows.h>

#include <psapi.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#ifdef _DEBUG
#include <crtdbg.h>
#endif

#include "../include/TermiNousPlugin.h"
#include "Plugins.h"

namespace {

int g_failures = 0, g_checks = 0;

void Check(bool ok, const std::string& what) {
    ++g_checks;
    if (!ok) {
        std::printf("FAIL   %s\n", what.c_str());
        ++g_failures;
    }
}

// A buffer of `size` bytes with guard bytes after it, which nothing may touch.
class Guarded {
public:
    static constexpr size_t kGuard = 32;
    static constexpr char kFill = '\xAB';
    explicit Guarded(size_t size) : size_(size), mem_(size + kGuard, kFill) {}
    char* data() { return mem_.data(); }
    size_t size() const { return size_; }
    // Nothing past the size given; and, if anything was written, a NUL within it.
    bool Intact() const {
        for (size_t i = size_; i < mem_.size(); ++i)
            if (mem_[i] != kFill) return false;
        bool written = false;
        for (size_t i = 0; i < size_; ++i) written = written || mem_[i] != kFill;
        if (!written) return true;
        for (size_t i = 0; i < size_; ++i)
            if (mem_[i] == '\0') return true;
        return false;
    }
    std::string text() const { return size_ ? std::string(mem_.data(), strnlen(mem_.data(), size_)) : std::string(); }

private:
    size_t size_;
    std::vector<char> mem_;
};

const size_t kSmallSizes[] = {0, 1, 2, 7};

// What a process holds, to see that loading and unloading gives everything back.
struct Holdings {
    DWORD handles = 0, gdi = 0, user = 0, threads = 0, windows = 0;
};

DWORD ThreadCount() {
    DWORD n = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 te{sizeof(te)};
    for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te))
        if (te.th32OwnerProcessID == GetCurrentProcessId()) ++n;
    CloseHandle(snap);
    return n;
}

// The process's top-level and message-only windows.
std::vector<HWND> Windows() {
    std::vector<HWND> out;
    EnumThreadWindows(GetCurrentThreadId(), [](HWND w, LPARAM l) {
        reinterpret_cast<std::vector<HWND>*>(l)->push_back(w);
        return TRUE;
    }, reinterpret_cast<LPARAM>(&out));
    HWND child = nullptr;
    while ((child = FindWindowExW(HWND_MESSAGE, child, nullptr, nullptr)) != nullptr) {
        DWORD pid = 0;
        GetWindowThreadProcessId(child, &pid);
        if (pid == GetCurrentProcessId()) out.push_back(child);
    }
    return out;
}

// The classes of the windows (top-level, message-only and their children) whose window procedure is in `module`:
// left after Unload, any message to one once the DLL is gone would run code that is no longer there.
std::string WindowsOf(HMODULE module) {
    MODULEINFO info{};
    if (!GetModuleInformation(GetCurrentProcess(), module, &info, sizeof(info))) return {};
    struct Scan {
        uintptr_t from, to;
        std::string found;
    } scan{reinterpret_cast<uintptr_t>(info.lpBaseOfDll), reinterpret_cast<uintptr_t>(info.lpBaseOfDll) + info.SizeOfImage, {}};
    auto look = [](HWND w, LPARAM l) -> BOOL {
        auto* sc = reinterpret_cast<Scan*>(l);
        const uintptr_t proc = static_cast<uintptr_t>(GetWindowLongPtrW(w, GWLP_WNDPROC));
        const uintptr_t classProc = static_cast<uintptr_t>(GetClassLongPtrW(w, GCLP_WNDPROC));
        if ((proc >= sc->from && proc < sc->to) || (classProc >= sc->from && classProc < sc->to)) {
            char cls[128] = "";
            GetClassNameA(w, cls, sizeof(cls));
            sc->found += std::string(sc->found.empty() ? "" : ", ") + cls;
        }
        return TRUE;
    };
    for (HWND w : Windows()) {
        look(w, reinterpret_cast<LPARAM>(&scan));
        EnumChildWindows(w, look, reinterpret_cast<LPARAM>(&scan));
    }
    return scan.found;
}

DWORD WindowCount() { return static_cast<DWORD>(Windows().size()); }

// The classes of the windows in `now` that weren't in `then`.
std::string NewWindowClasses(const std::vector<HWND>& then, const std::vector<HWND>& now) {
    std::string out;
    for (HWND w : now) {
        if (std::find(then.begin(), then.end(), w) != then.end()) continue;
        char cls[128] = "";
        GetClassNameA(w, cls, sizeof(cls));
        out += std::string(out.empty() ? "" : ", ") + cls;
    }
    return out;
}

Holdings Now() {
    // Messages still queued (such as a window being destroyed) are handled first, and threads that are ending end.
    MSG msg;
    for (int i = 0; i < 20; ++i) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
        Sleep(10);
    }
    Holdings h;
    GetProcessHandleCount(GetCurrentProcess(), &h.handles);
    h.gdi = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    h.user = GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS);
    h.threads = ThreadCount();
    h.windows = WindowCount();
    return h;
}

HWND g_main = nullptr;  // the stand-in terminal window, hidden

// --- A stand-in host: no settings, no sessions; every call answered safely ---
TnHostApi FakeHost() {
    TnHostApi api{};
    api.apiVersion = TN_PLUGIN_API_VERSION;
    api.host = &api;
    api.MainWindow = [](void*) -> void* { return g_main; };
    api.ActiveMonitor = [](void*) -> void* { return MonitorFromWindow(g_main, MONITOR_DEFAULTTOPRIMARY); };
    api.Theme = [](void*) -> const char* { return "dark"; };
    api.ProgramPath = [](void*) -> const wchar_t* { return L"C:\\nowhere\\Termi-nous.exe"; };
    api.ShowBanner = [](void*, const char*, int) {};
    api.GetSetting = [](void*, const char*, char*, size_t) -> size_t { return 0; };
    api.SetSetting = [](void*, const char*, const char*, char* error, size_t size) -> int {
        if (error && size) error[0] = '\0';
        return 0;
    };
    api.ContributionsChanged = [](void*, const char*) {};
    api.SetBarMark = [](void*, const char*, const char*, const char*, uint32_t, int) {};
    api.AddDialog = [](void*, void*) {};
    api.RemoveDialog = [](void*, void*) {};
    api.GetActiveSession = [](void*, void*, void (*)(void*, const TnActiveSession*)) -> int { return 0; };
    api.SetSidePanel = [](void*, const char*, void*, int) {};
    api.OpenProfile = [](void*, const char*, const char*, const char*) {};
    api.OpenProfileElevated = [](void*, const char*, const char*) {};
    api.TypeIntoActiveSession = [](void*, const char*, int) -> int { return 0; };
    api.OpenShellIn = [](void*, const char*) {};
    api.TypeSecretIntoActiveSession = [](void*, const char*, int, char* why, size_t size) -> int {
        if (why && size) why[0] = '\0';
        return 0;
    };
    api.EmbedWindow = [](void*, void*, void*) -> int { return 0; };
    api.GetSessionText = [](void*, int, void*, void (*)(void*, const char*, size_t, int)) -> int { return 0; };
    api.GetSessionState = [](void*, uint64_t, void*, void (*)(void*, const TnSessionState*)) -> int { return 0; };
    api.TypeIntoSession = [](void*, uint64_t, const char*, int) -> int { return 0; };
    api.GetSessionTextOf = [](void*, uint64_t, int, void*, void (*)(void*, const char*, size_t, int)) -> int { return 0; };
    api.InvokePluginAction = [](void*, const char*, const char*, const char*, char* error, size_t size) -> int {
        if (error && size) error[0] = '\0';
        return 0;
    };
    api.ReadSavedPassword = [](void*, const char*, const char*, void*, void*, void (*)(void*, const char*, size_t),
                               char* error, size_t size) -> int {
        if (error && size) error[0] = '\0';
        return 0;
    };
    api.ChooseSavedPassword = [](void*, void*, char*, size_t) -> int { return 0; };
    return api;
}

const char* const kJunk[] = {nullptr, "", "no such thing", "\xff\xfe invalid UTF-8 \xc0\x80", "../../..\\x"};

std::string LongJunk() { return std::string(70000, 'q'); }

template <typename F>
void EachJunk(F f) {
    for (const char* s : kJunk) f(s);
    const std::string big = LongJunk();
    f(big.c_str());
}

// Where the test is, for the report if a plugin crashes.
std::string g_where;
const char* g_step = "";

LONG WINAPI ReportCrash(EXCEPTION_POINTERS* e) {
    std::printf("FAIL   %s crashed in %s (exception 0x%08lX at %p)\n", g_where.c_str(), g_step,
                e && e->ExceptionRecord ? e->ExceptionRecord->ExceptionCode : 0ul,
                e && e->ExceptionRecord ? e->ExceptionRecord->ExceptionAddress : nullptr);
    std::fflush(stdout);
    return EXCEPTION_CONTINUE_SEARCH;
}

struct Lists {
    std::vector<std::string> sections, profiles, commands, menuIds;
};

// Everything a plugin offers that needs no user: lists, unknown ids, null pointers, guarded buffers.
void Exercise(const TnPlugin& p, const std::string& name, Lists& lists, bool firstTime) {
    const std::string who = name + ": ";
    auto guarded = [&](const std::string& what, const std::function<void(char*, size_t)>& call) {
        call(nullptr, 0);
        for (size_t n : kSmallSizes) {
            Guarded g(n);
            call(g.data(), g.size());
            Check(g.Intact(), who + what + " wrote past a " + std::to_string(n) + "-byte buffer, or left no NUL");
        }
    };
    lists = {};
    g_step = "CanUnload";
    if (p.CanUnload) guarded("CanUnload", [&](char* b, size_t n) { (void)p.CanUnload(b, n); });
    g_step = "Sections";
    if (p.Sections)
        p.Sections(&lists, [](void* c, const TnSection* s) {
            Check(s && s->name && *s->name, "a section without a name");
            if (s && s->name) static_cast<Lists*>(c)->sections.push_back(s->name);
        });
    g_step = "Profiles";
    if (p.Profiles)
        p.Profiles(&lists, [](void* c, const TnProfile* pr) {
            Check(pr && pr->id && pr->name && pr->section, "a profile without an id, name or section");
            if (pr && pr->id) static_cast<Lists*>(c)->profiles.push_back(pr->id);
        });
    g_step = "Commands";
    if (p.Commands)
        p.Commands(&lists, [](void* c, const TnCommand* cmd) {
            Check(cmd && cmd->id && cmd->label, "a command without an id or label");
            if (cmd && cmd->id) static_cast<Lists*>(c)->commands.push_back(cmd->id);
        });
    g_step = "SectionMenu";
    if (p.SectionMenu) {
        auto add = [](void* c, const TnMenuItem* item) {
            Check(item && item->id && item->label, "a menu row without an id or label");
            if (item && item->id) static_cast<Lists*>(c)->menuIds.push_back(item->id);
        };
        for (const std::string& s : lists.sections) p.SectionMenu(s.c_str(), &lists, add);
        EachJunk([&](const char* s) { p.SectionMenu(s, &lists, add); });
    }
    g_step = "Variants";
    if (p.Variants) {
        auto add = [](void*, const TnMenuItem* item) { Check(item && item->id, "a variant without an id"); };
        EachJunk([&](const char* s) { p.Variants(s, nullptr, add); });
    }
    g_step = "MenuItemChosen";
    if (p.MenuItemChosen) EachJunk([&](const char* s) { p.MenuItemChosen(s); });
    g_step = "RunCommand";
    if (p.RunCommand) EachJunk([&](const char* s) { p.RunCommand(s); });
    g_step = "BarMarkClicked";
    if (p.BarMarkClicked) EachJunk([&](const char* s) { p.BarMarkClicked(s); });
    g_step = "SettingsChanged";
    if (p.SettingsChanged) p.SettingsChanged();
    g_step = "VariantChosen";
    if (p.VariantChosen)
        EachJunk([&](const char* s) {
            (void)p.VariantChosen(s, nullptr, 0);
            for (size_t n : {size_t(1), size_t(2), size_t(8)}) {
                Guarded g(n);
                g.data()[0] = '\0';
                (void)p.VariantChosen(s, g.data(), g.size());
                Check(g.Intact(), who + "VariantChosen wrote past a " + std::to_string(n) + "-byte buffer");
            }
        });
    g_step = "OpenSession";
    if (p.OpenSession) {
        TnSessionIo io{nullptr, [](void*, const char*, size_t) {}, [](void*, int) {}};
        EachJunk([&](const char* s) {
            guarded("OpenSession of an unknown profile", [&](char* b, size_t n) {
                TnSession session{};
                const int opened = p.OpenSession(s, nullptr, 80, 24, &io, &session, b, n);
                Check(!opened, who + "OpenSession opened a profile it doesn't have");
                if (opened && session.Close) session.Close(session.self);
            });
        });
    }
    g_step = "HandleAction";
    if (p.HandleAction)
        EachJunk([&](const char* s) {
            guarded("HandleAction", [&](char* b, size_t n) { (void)p.HandleAction(s, s, b, n); });
        });
    g_step = "SearchFiles";
    if (p.SearchFiles && firstTime)
        for (const char* q : {static_cast<const char*>(nullptr), "", "zz-termi-nous-no-such-file-zz"}) {
            (void)p.SearchFiles(q, 0, nullptr, [](void*, const char*, int) {}, nullptr, 0);
            Guarded g(1);
            (void)p.SearchFiles(q, 3, nullptr, [](void*, const char* path, int) { Check(path != nullptr, "a null path"); },
                                g.data(), g.size());
            Check(g.Intact(), who + "SearchFiles wrote past a 1-byte provider buffer");
        }
    g_step = "ReadSecret";
    if (p.ReadSecret)
        EachJunk([&](const char* s) {
            guarded("ReadSecret", [&](char* b, size_t n) {
                (void)p.ReadSecret(s, s, nullptr, nullptr, [](void*, const char*, size_t) {}, b, n);
            });
        });
}

void TestPlugin(const std::filesystem::path& dll) {
    const std::string name = dll.stem().string();
    g_where = name;
    g_step = "Load";
    TnHostApi host = FakeHost();
    const Holdings before = Now();
    const std::vector<HWND> windowsBefore = Windows();
    Holdings settled{};  // after the first two rounds, which may set up for good what Windows keeps
#if defined(_DEBUG) && !defined(__SANITIZE_ADDRESS__)
    _CrtMemState heapBefore{}, heapAfter{}, diff{};
#endif
    constexpr int kCycles = 6;
    for (int cycle = 0; cycle < kCycles; ++cycle) {
        HMODULE module = LoadLibraryW(dll.c_str());
        if (!module) {
            Check(false, name + ": couldn't be loaded (" + std::to_string(GetLastError()) + ")");
            return;
        }
        auto get = reinterpret_cast<TnGetPluginFunction>(GetProcAddress(module, "TnGetPlugin"));
        Check(get != nullptr, name + ": doesn't export TnGetPlugin");
        const TnPlugin* p = get ? get() : nullptr;
        Check(p && p->apiVersion == TN_PLUGIN_API_VERSION && p->id && p->name && p->Load && p->Unload,
              name + ": its TnPlugin is incomplete or of another version");
        if (!p || !p->Load || !p->Unload || p->apiVersion != TN_PLUGIN_API_VERSION) {
            FreeLibrary(module);
            return;
        }
        // The first time with no error buffer at all; then guarded ones.
        int loaded = 0;
        if (cycle == 0) {
            loaded = p->Load(&host, nullptr, 0);
        } else {
            Guarded g(kSmallSizes[cycle % 4]);
            loaded = p->Load(&host, g.data(), g.size());
            Check(g.Intact(), name + ": Load wrote past its error buffer");
        }
        Check(loaded == 1, name + ": didn't load against the stand-in host");
        if (loaded) {
            Lists lists;
            Exercise(*p, name, lists, cycle == 0);
            if (cycle == 0)
                std::printf("       %-12s %zu sections, %zu profiles, %zu commands, %zu menu rows\n", name.c_str(),
                            lists.sections.size(), lists.profiles.size(), lists.commands.size(), lists.menuIds.size());
            g_step = "Unload";
            p->Unload();
        }
        {
            const std::string left = WindowsOf(module);
            Check(left.empty(), name + ": left its windows behind after Unload (" + left + ")");
        }
        FreeLibrary(module);
#if defined(_DEBUG) && !defined(__SANITIZE_ADDRESS__)
        if (cycle == 1) _CrtMemCheckpoint(&heapBefore);  // after the first rounds, which may set up for good
#endif
        if (cycle == 1) settled = Now();
    }
#if defined(_DEBUG) && !defined(__SANITIZE_ADDRESS__)
    Check(_CrtCheckMemory() != 0, name + ": the heap was damaged");
    _CrtMemCheckpoint(&heapAfter);
    const bool grew = _CrtMemDifference(&diff, &heapBefore, &heapAfter) && static_cast<intptr_t>(diff.lCounts[_NORMAL_BLOCK]) > 0;
    Check(!grew, name + ": " + std::to_string(diff.lCounts[_NORMAL_BLOCK]) + " blocks (" +
                     std::to_string(diff.lSizes[_NORMAL_BLOCK]) + " bytes) left allocated after loading and unloading");
    if (grew) _CrtMemDumpAllObjectsSince(&heapBefore);
#endif
    const Holdings after = Now();
    // Windows of Windows' own (text services, COM's) may stay once the thread has used them: what counts is growth.
    Check(after.windows <= settled.windows, name + ": windows grew over the later rounds (" +
                                                NewWindowClasses(windowsBefore, Windows()) + ")");
    Check(after.threads <= before.threads, name + ": left threads running (" + std::to_string(before.threads) + " -> " +
                                               std::to_string(after.threads) + ")");
    // Handles and GDI and USER objects may be kept by Windows once a DLL has used something (Winsock, a font, a theme,
    // a COM class): what counts is growth over the rounds after the first two, which would be a leak in each.
    constexpr DWORD kRounds = kCycles - 2;
    Check(after.handles <= settled.handles + kRounds, name + ": handles grew " + std::to_string(settled.handles) + " -> " +
                                                          std::to_string(after.handles) + " over " + std::to_string(kRounds) + " rounds");
    Check(after.gdi <= settled.gdi, name + ": GDI objects grew " + std::to_string(settled.gdi) + " -> " +
                                        std::to_string(after.gdi) + " over " + std::to_string(kRounds) + " rounds");
    Check(after.user <= settled.user, name + ": USER objects grew " + std::to_string(settled.user) + " -> " +
                                          std::to_string(after.user) + " over " + std::to_string(kRounds) + " rounds");
}

// --- Termi-nous's own side, through the probe plugin ---
class FakePluginHost : public tn::PluginHost {
public:
    std::vector<std::string> said;
    HWND MainWindow() override { return g_main; }
    HMONITOR ActiveMonitorForPlugins() override { return MonitorFromWindow(g_main, MONITOR_DEFAULTTOPRIMARY); }
    std::string Theme() override { return "dark"; }
    void ShowBanner(const std::string& text, int) override { said.push_back(text); }
    void PluginContributionsChanged() override {}
    void PluginMarksChanged() override {}
    bool ActiveSessionForPlugins(ActiveSession&) override { return false; }
    bool SessionStateForPlugins(uint64_t, SessionState&) override { return false; }
    bool TypeIntoSession(uint64_t, const std::string&, bool) override { return false; }
    bool SessionTextOfForPlugins(uint64_t, int, std::string&, int&) override { return false; }
    void OpenPluginProfile(const std::string&, const std::string&, const std::string&) override {}
    void OpenPluginProfileElevated(const std::string&, const std::string&) override {}
    bool TypeIntoActiveSession(const std::string&, bool) override { return false; }
    void OpenShellIn(const std::string&) override {}
    bool TypeSecretIntoActiveSession(const char*, bool, std::string& why) override {
        why = "no session";
        return false;
    }
    void EmbeddedWindowsChanged() override {}
    bool SessionTextForPlugins(int, std::string&, int&) override { return false; }
};

void TestHostSide(const std::filesystem::path& probeFolder) {
    FakePluginHost fake;
    tn::PluginManager manager(fake);
    manager.LoadFolder(probeFolder, {});
    HMODULE probe = GetModuleHandleW((probeFolder / "probe.dll").c_str());
    auto get = probe ? reinterpret_cast<const TnHostApi* (*)()>(GetProcAddress(probe, "ProbeHost")) : nullptr;
    const TnHostApi* api = get ? get() : nullptr;
    Check(api != nullptr, "host side: the probe plugin wasn't loaded, or wasn't given the host API");
    if (!api) return;
    void* h = api->host;
    auto guarded = [&](const std::string& what, const std::function<void(char*, size_t)>& call) {
        call(nullptr, 0);
        for (size_t n : kSmallSizes) {
            Guarded g(n);
            call(g.data(), g.size());
            Check(g.Intact(), "host side: " + what + " wrote past a " + std::to_string(n) + "-byte buffer, or left no NUL");
        }
    };
    Check(api->apiVersion == TN_PLUGIN_API_VERSION, "host side: the API version");
    Check(api->Theme(h) != nullptr && api->ProgramPath(h) != nullptr, "host side: Theme and ProgramPath give text");
    EachJunk([&](const char* s) {
        api->ShowBanner(h, s, 0);
        // Read only: these keys aren't settings.
        (void)api->GetSetting(h, s, nullptr, 0);
        guarded("GetSetting", [&](char* b, size_t n) { (void)api->GetSetting(h, s, b, n); });
        // Never written: neither is JSON.
        guarded("SetSetting", [&](char* b, size_t n) {
            Check(api->SetSetting(h, s, s, b, n) == 0, "host side: SetSetting took something that isn't JSON");
        });
        api->ContributionsChanged(h, s);
        api->SetBarMark(h, s, s, s, 0, 1);
        api->SetBarMark(h, s, s, s, 0, 0);
        api->SetSidePanel(h, s, nullptr, 0);
        api->OpenProfile(h, s, s, s);
        api->OpenProfileElevated(h, s, s);
        (void)api->TypeIntoActiveSession(h, s, 0);
        api->OpenShellIn(h, s);
        guarded("TypeSecretIntoActiveSession", [&](char* b, size_t n) { (void)api->TypeSecretIntoActiveSession(h, s, 0, b, n); });
        (void)api->TypeIntoSession(h, 12345, s, 0);
        guarded("InvokePluginAction", [&](char* b, size_t n) {
            Check(api->InvokePluginAction(h, s, s, s, b, n) == 0, "host side: InvokePluginAction of no plugin");
        });
        guarded("ReadSavedPassword", [&](char* b, size_t n) {
            Check(api->ReadSavedPassword(h, s, s, nullptr, nullptr, [](void*, const char*, size_t) {}, b, n) == 0,
                  "host side: ReadSavedPassword of nothing saved");
            Check(api->ReadSavedPassword(h, s, s, nullptr, nullptr, nullptr, b, n) == 0,
                  "host side: ReadSavedPassword without a callback");
        });
    });
    // Names that are well formed but not there.
    for (const char* ref : {"cred:Termi-nous test entry that is not there 7f3a", "vault:no-such-secret-7f3a", "bw:7f3a",
                            "keepass:C:\\nowhere.kdbx|x"})
        guarded(std::string("ReadSavedPassword(") + ref + ")", [&](char* b, size_t n) {
            Check(api->ReadSavedPassword(h, ref, "for a test", nullptr, nullptr, [](void*, const char*, size_t) {}, b, n) == 0,
                  std::string("host side: ReadSavedPassword read ") + ref);
        });
    Check(api->ChooseSavedPassword(h, nullptr, nullptr, 0) == 0, "host side: ChooseSavedPassword with no buffer");
    api->AddDialog(h, nullptr);
    api->RemoveDialog(h, nullptr);
    Check(api->GetActiveSession(h, nullptr, nullptr) == 0, "host side: GetActiveSession without a callback");
    Check(api->EmbedWindow(h, nullptr, nullptr) == 0, "host side: EmbedWindow of no session");
    int bogus = 0;
    Check(api->EmbedWindow(h, &bogus, g_main) == 0, "host side: EmbedWindow of something that isn't a session");
    for (int what = -1; what <= 6; ++what) {
        Check(api->GetSessionText(h, what, nullptr, nullptr) == 0, "host side: GetSessionText without a callback");
        Check(api->GetSessionTextOf(h, 12345, what, nullptr, nullptr) == 0, "host side: GetSessionTextOf without a callback");
    }
    Check(api->GetSessionState(h, 12345, nullptr, nullptr) == 0, "host side: GetSessionState without a callback");
    manager.UnloadAll();
}

}  // namespace

int main(int argc, char** argv) {
#ifdef _DEBUG
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);
#endif
    // No error boxes from Windows for a DLL that can't be loaded: the test says so instead.
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    SetUnhandledExceptionFilter(ReportCrash);
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    const std::filesystem::path here = std::filesystem::path(self).parent_path();
    const std::filesystem::path folder = argc > 1 ? std::filesystem::path(argv[1]) : here / "plugins";
    WNDCLASSW wc{};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"TermiNousContractTestMain";
    RegisterClassW(&wc);
    g_main = CreateWindowExW(0, wc.lpszClassName, L"Termi-nous (test)", WS_OVERLAPPEDWINDOW, 0, 0, 400, 300, nullptr,
                             nullptr, wc.hInstance, nullptr);

    int plugins = 0;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(folder, ec)) {
        if (entry.path().extension() != ".dll") continue;
        ++plugins;
        TestPlugin(entry.path());
        std::printf("%s     %s\n", g_failures ? "..." : "ok ", entry.path().filename().string().c_str());
        std::fflush(stdout);
    }
    Check(plugins > 0, "no plugins found in " + folder.string());
    TestHostSide(here / "test_plugins");
    std::printf("ok     host side (PluginManager, through the probe plugin)\n");
    DestroyWindow(g_main);
    std::printf("%d plugins, %d checks, %d failed\n", plugins, g_checks, g_failures);
    return g_failures ? 1 : 0;
}
