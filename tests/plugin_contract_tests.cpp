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
//   plugin_contract_tests --self-test       shows that each check catches what it is there for: runs itself on the probe
//                                           plugin made to break a rule (TN_PROBE_FAULT, see probe_plugin.cpp), and
//                                           expects each run to fail, saying why
#include <winsock2.h>
#include <windows.h>

#include <psapi.h>
#include <tlhelp32.h>

#include <algorithm>
#include <atomic>
#include <deque>
#include <map>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#ifdef _DEBUG
#include <crtdbg.h>
#endif

#include "../include/TermiNousPlugin.h"
#include "ErrorLog.h"
#include "Plugins.h"
#include "SecretVault.h"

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

// The module each thread began in. Not those of ntdll: they are Windows' thread pool, which starts them for loading DLLs
// and looking up names, and ends them when it likes. (So work that a plugin leaves in the pool isn't seen.)
std::vector<std::string> ThreadStarts() {
    using Query = LONG(NTAPI*)(HANDLE, int, void*, ULONG, ULONG*);
    static const auto query = reinterpret_cast<Query>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationThread")));
    std::vector<std::string> out;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 te{sizeof(te)};
    for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te)) {
        if (te.th32OwnerProcessID != GetCurrentProcessId()) continue;
        void* start = nullptr;
        if (HANDLE thread = OpenThread(THREAD_QUERY_INFORMATION, FALSE, te.th32ThreadID)) {
            if (query) query(thread, 9 /* ThreadQuerySetWin32StartAddress */, &start, sizeof(start), nullptr);
            CloseHandle(thread);
        }
        HMODULE module = nullptr;
        char name[MAX_PATH] = "?";
        if (start && GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCWSTR>(start), &module))
            GetModuleBaseNameA(GetCurrentProcess(), module, name, MAX_PATH);
        if (_stricmp(name, "ntdll.dll") != 0) out.push_back(name);
    }
    CloseHandle(snap);
    return out;
}

DWORD ThreadCount() { return static_cast<DWORD>(ThreadStarts().size()); }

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
// Top-level settings the stand-in host has (none, but for the session tests), as JSON text.
std::map<std::string, std::string> g_settings;
int g_hostTag = 0;  // what plugins pass back as `host`: never read
std::vector<std::string> g_banners;  // what plugins showed, copied as they showed it

TnHostApi FakeHost() {
    TnHostApi api{};
    api.apiVersion = TN_PLUGIN_API_VERSION;
    api.host = &g_hostTag;
    api.MainWindow = [](void*) -> void* { return g_main; };
    api.ActiveMonitor = [](void*) -> void* { return MonitorFromWindow(g_main, MONITOR_DEFAULTTOPRIMARY); };
    api.Theme = [](void*) -> const char* { return "dark"; };
    api.ProgramPath = [](void*) -> const wchar_t* { return L"C:\\nowhere\\Termi-nous.exe"; };
    api.ShowBanner = [](void*, const char* text, int) {
        if (text) g_banners.push_back(text);
    };
    api.GetSetting =[](void*, const char* key, char* buffer, size_t size) -> size_t {
        const auto it = key ? g_settings.find(key) : g_settings.end();
        if (it == g_settings.end()) return 0;
        const size_t need = it->second.size() + 1;
        if (buffer && size >= need) std::memcpy(buffer, it->second.c_str(), need);
        return need;
    };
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
    api.ShowErrorBanner = [](void*, const char* text, int, const char* helpFile, const char* section) {
        if (text) g_banners.push_back(text);
        Check(helpFile && *helpFile && section && *section, "a plugin's error banner names no help");
    };
    api.ShowHelp = [](void*, const char*, const char*) {};
    api.SendKeyToSession = [](void*, uint64_t, uint32_t, uint32_t, const char*) -> int { return 0; };
    api.GetHosts = [](void*, const char* plugin, char* buffer, size_t size) -> size_t {
        const auto it = plugin ? g_settings.find(std::string(plugin) + "Hosts") : g_settings.end();  // "telnetHosts"
        if (it == g_settings.end()) return 0;
        const size_t need = it->second.size() + 1;
        if (buffer && size >= need) std::memcpy(buffer, it->second.c_str(), need);
        return need;
    };
    api.SaveHosts = [](void*, const char*, const char*, char* error, size_t size) -> int {
        if (error && size) error[0] = '\0';
        return 0;
    };
    api.AddHost = [](void*, const char*, const char*, char* name, size_t nameSize, char* error, size_t size) -> int {
        if (name && nameSize) name[0] = '\0';
        if (error && size) error[0] = '\0';
        return 0;
    };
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
    return EXCEPTION_EXECUTE_HANDLER;  // ends the process, with the exception code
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
    g_step = "GetSettingsTab";
    if (p.GetSettingsTab) {
        p.GetSettingsTab(nullptr, nullptr);
        struct TabCheck {
            std::string name;
            bool got = false;
        } tc{name};
        p.GetSettingsTab(&tc, [](void* c, const TnSettingsTab* t) {
            auto* x = static_cast<TabCheck*>(c);
            x->got = true;
            Check(t && t->title && *t->title, x->name + ": GetSettingsTab returned a tab with no title");
            if (!t) return;
            for (size_t i = 0; i < t->itemCount; ++i)
                Check(t->items && t->items[i].label && *t->items[i].label && t->items[i].value,
                      x->name + ": GetSettingsTab returned an incomplete item");
            for (size_t i = 0; i < t->actionCount; ++i)
                Check(t->actions && t->actions[i].id && *t->actions[i].id && t->actions[i].label && *t->actions[i].label,
                      x->name + ": GetSettingsTab returned an incomplete action");
        });
        Check(tc.got, name + ": GetSettingsTab didn't provide a tab");
    }
    g_step = "RunSettingsAction";
    if (p.RunSettingsAction) {
        EachJunk([&](const char* s) {
            Check(p.RunSettingsAction(s, nullptr) == 0, name + ": RunSettingsAction accepted an unknown action");
        });
    }
    g_step = "ListSaveTargets";
    if (p.ListSaveTargets) {
        p.ListSaveTargets(nullptr, nullptr);
        p.ListSaveTargets(const_cast<std::string*>(&name), [](void* c, const char* id, const char* label) {
            const auto* n = static_cast<const std::string*>(c);
            Check(id && *id && label && *label, *n + ": ListSaveTargets returned an incomplete target");
        });
    }
    g_step = "SaveSecret";
    if (p.SaveSecret) {
        EachJunk([&](const char* s) {
            guarded("SaveSecret", [&](char* b, size_t n) {
                Guarded refBuf(n);
                const int r = p.SaveSecret(s, s, s, s, nullptr, refBuf.data(), refBuf.size(), b, n);
                Check(r <= 0, name + ": SaveSecret accepted a junk target");
                Check(refBuf.Intact(), name + ": SaveSecret wrote past its ref buffer");
            });
        });
    }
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
        // The banners it showed are the test's own keeping, not the plugin's: forgotten each round, so they don't
        // count as blocks it left.
        g_banners.clear();
        g_banners.shrink_to_fit();
#if defined(_DEBUG) && !defined(__SANITIZE_ADDRESS__)
        if (cycle == 1) _CrtMemCheckpoint(&heapBefore);  // after the first rounds, which may set up for good
#endif
        // Windows' own USER objects can be one fewer for a moment: the more of the two rounds is what is usual.
        if (cycle < 2) {
            const DWORD user = settled.user;
            settled = Now();
            settled.user = std::max(settled.user, user);
        }
    }
#if defined(_DEBUG) && !defined(__SANITIZE_ADDRESS__)
    Check(_CrtCheckMemory() != 0, name + ": the heap was damaged");
    _CrtMemCheckpoint(&heapAfter);
    const bool grew = _CrtMemDifference(&diff, &heapBefore, &heapAfter) && static_cast<intptr_t>(diff.lCounts[_NORMAL_BLOCK]) > 0;
    Check(!grew, name + ": " + std::to_string(diff.lCounts[_NORMAL_BLOCK]) + " blocks (" +
                     std::to_string(diff.lSizes[_NORMAL_BLOCK]) + " bytes) left allocated after loading and unloading");
    if (grew) _CrtMemDumpAllObjectsSince(&heapBefore);
#endif
    Holdings after = Now();
    // Threads that Windows made for the plugin (COM, WebView2) take a moment to end.
    std::string starts;
    for (int i = 0; i < 20 && after.threads > before.threads; ++i) after = Now();
    for (const std::string& start : ThreadStarts()) starts += " " + start;
    // Windows of Windows' own (text services, COM's) may stay once the thread has used them: what counts is growth.
    Check(after.windows <= settled.windows, name + ": windows grew over the later rounds (" +
                                                NewWindowClasses(windowsBefore, Windows()) + ")");
    Check(after.threads <= before.threads, name + ": left threads running (" + std::to_string(before.threads) + " -> " +
                                               std::to_string(after.threads) + ":" + starts + ")");
    // Handles and GDI and USER objects may be kept by Windows once a DLL has used something (Winsock, a font, a theme,
    // a COM class): what counts is growth over the rounds after the first two (two handles and one USER object of slack
    // for what Windows opens on its own time; one leaked in each round is four).
    constexpr DWORD kRounds = kCycles - 2;
    Check(after.handles <= settled.handles + 2, name + ": handles grew " + std::to_string(settled.handles) + " -> " +
                                                          std::to_string(after.handles) + " over " + std::to_string(kRounds) + " rounds");
    Check(after.gdi <= settled.gdi, name + ": GDI objects grew " + std::to_string(settled.gdi) + " -> " +
                                        std::to_string(after.gdi) + " over " + std::to_string(kRounds) + " rounds");
    Check(after.user <= settled.user + 1, name + ": USER objects grew " + std::to_string(settled.user) + " -> " +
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
    void ShowErrorBannerFor(const std::string& text, int, const std::string&, const std::string&) override { said.push_back(text); }
    void ShowHelp(const std::string&, const std::string&) override {}
    void PluginContributionsChanged() override {}
    void PluginMarksChanged() override {}
    bool ActiveSessionForPlugins(ActiveSession&) override { return false; }
    bool SessionStateForPlugins(uint64_t, SessionState&) override { return false; }
    bool TypeIntoSession(uint64_t, const std::string&, bool) override { return false; }
    bool SendKeyToSession(uint64_t, unsigned, unsigned, const std::string&) override { return false; }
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

// API 9 on Termi-nous's side: the unified Settings tabs (taken from the probe, which TN_PROBE_TAB makes well formed,
// messy, or silent) and saving a new credential into the Secret Vault, Credential Manager, or a plugin's target.
void TestHostSettingsAndSaving(tn::PluginManager& manager) {
    using Pairs = std::vector<std::pair<std::string, std::string>>;
    tn::PluginManager::SettingsTab tab;

    // Well formed: everything the plugin gave, as it gave it.
    SetEnvironmentVariableA("TN_PROBE_TAB", nullptr);
    Check(manager.GetSettingsTab("probe", tab), "host side: GetSettingsTab of the loaded probe");
    Check(tab.pluginId == "probe" && tab.title == "Probe Tab" && tab.subtitle == "Probe subtitle" &&
              tab.details == "Probe details",
          "host side: GetSettingsTab keeps the plugin's title, subtitle and details");
    Check(tab.items == Pairs{{"Host", "a"}} && tab.actions == Pairs{{"refresh", "Refresh"}},
          "host side: GetSettingsTab keeps the plugin's item and action");

    // Messy: rows without a label and actions without an id or label are left out; a null value becomes "".
    SetEnvironmentVariableA("TN_PROBE_TAB", "messy");
    Check(manager.GetSettingsTab("probe", tab), "host side: GetSettingsTab of a messy tab");
    Check(tab.items == Pairs({{"Host", "a"}, {"NullValue", ""}}),
          "host side: GetSettingsTab leaves out unlabelled rows and blanks a null value");
    Check(tab.actions == Pairs{{"refresh", "Refresh"}},
          "host side: GetSettingsTab leaves out actions with no id or no label");

    // Silent: the host's own rows, from the plugin's entry; no Open Settings button, as the probe has no ShowSettings.
    SetEnvironmentVariableA("TN_PROBE_TAB", "none");
    Check(manager.GetSettingsTab("probe", tab), "host side: GetSettingsTab when the plugin provides nothing");
    Check(tab.title == "Probe" && tab.subtitle == "Keeps the host API, for tests." && tab.details.empty(),
          "host side: the fallback tab is titled and described from the plugin's entry");
    Check(tab.items == Pairs({{"Version", "1.0"}, {"Status", "Loaded"}}) && tab.actions.empty(),
          "host side: the fallback tab shows the version and status, and no actions");
    SetEnvironmentVariableA("TN_PROBE_TAB", nullptr);

    // Plugins that aren't loaded have no tab, and leave nothing behind in the one passed in.
    tab.title = "stale";
    EachJunk([&](const char* s) {
        Check(!manager.GetSettingsTab(s ? s : "", tab), "host side: GetSettingsTab of a plugin that isn't loaded");
    });
    Check(tab.title.empty() && tab.items.empty() && tab.actions.empty(),
          "host side: GetSettingsTab clears the tab it is given when there is none");

    const auto tabs = manager.SettingsTabs();
    Check(std::count_if(tabs.begin(), tabs.end(), [](const auto& t) { return t.pluginId == "probe"; }) == 1,
          "host side: SettingsTabs has the probe's tab once");
    Check(std::is_sorted(tabs.begin(), tabs.end(),
                         [](const auto& a, const auto& b) { return _stricmp(a.title.c_str(), b.title.c_str()) < 0; }),
          "host side: SettingsTabs are in order of title");

    Check(manager.RunSettingsAction("probe", "refresh", nullptr), "host side: RunSettingsAction passes on a refresh");
    Check(!manager.RunSettingsAction("probe", "", nullptr), "host side: RunSettingsAction with no action");
    Check(!manager.RunSettingsAction("probe", "_openSettings", nullptr),
          "host side: RunSettingsAction's Open Settings for a plugin without ShowSettings");
    EachJunk([&](const char* s) {
        const std::string junk = s ? s : "";
        Check(!manager.RunSettingsAction("probe", junk, nullptr), "host side: RunSettingsAction of an unknown action");
        Check(!manager.RunSettingsAction(junk, "refresh", nullptr), "host side: RunSettingsAction of an unknown plugin");
    });

    // The save targets: the Secret Vault and Credential Manager first, then the plugins', each once.
    const auto targets = manager.ListSaveTargets();
    Check(targets.size() >= 3 && targets[0].first == "vault" && targets[1].first == "cred",
          "host side: ListSaveTargets starts with the Secret Vault and Credential Manager");
    Check(std::count_if(targets.begin(), targets.end(),
                        [](const auto& t) { return t.first == "probe-target" && t.second == "Probe Target"; }) == 1,
          "host side: ListSaveTargets has the probe's target once");
    for (size_t i = 0; i < targets.size(); ++i) {
        Check(!targets[i].first.empty() && !targets[i].second.empty(), "host side: a save target with no id or label");
        for (size_t j = i + 1; j < targets.size(); ++j)
            Check(targets[i].first != targets[j].first, "host side: two save targets share the id " + targets[i].first);
    }

    std::string ref = "stale", why = "stale";
    Check(manager.SaveSecretToTarget("probe-target", "web", "ops", "pw", nullptr, ref, why) && ref == "probe:web" &&
              why.empty(),
          "host side: SaveSecretToTarget passes the plugin's ref back");
    Check(!manager.SaveSecretToTarget("probe-target", "fail", "ops", "pw", nullptr, ref, why) && ref.empty() &&
              why == "probe refused",
          "host side: SaveSecretToTarget passes the plugin's reason back");
    EachJunk([&](const char* s) {
        Check(!manager.SaveSecretToTarget(s ? s : "", "web", "ops", "pw", nullptr, ref, why) && ref.empty() &&
                  !why.empty(),
              "host side: SaveSecretToTarget into a target nobody has");
    });
    Check(why == "That credential manager isn't available.", "host side: the reason for a target nobody has");

    // Credential Manager: a name it can't take, a reserved one, an empty secret; then one saved, read and deleted.
    for (const char* bad : {"", "has*star", "Termi-nous reserved"}) {
        Check(!manager.SaveSecretToTarget("cred", bad, "u", "pw", nullptr, ref, why) && ref.empty() && !why.empty(),
              std::string("host side: SaveSecretToTarget(cred) took the name \"") + bad + "\"");
    }
    Check(!manager.SaveSecretToTarget("cred", "TermiNousContractTestCred_7f3a", "u", "", nullptr, ref, why) &&
              !why.empty(),
          "host side: SaveSecretToTarget(cred) took an empty secret");
    const std::string credName = "TermiNousContractTestCred_7f3a";
    if (manager.SaveSecretToTarget("cred", credName, "tester", "Pass\xC3\xA9#1", nullptr, ref, why)) {
        Check(ref == "cred:" + credName, "host side: SaveSecretToTarget(cred) answers a cred: ref");
        std::string secret;
        Check(manager.ReadSavedPassword(ref, "for a test", nullptr, secret, why) && secret == "Pass\xC3\xA9#1",
              "host side: the credential saved reads back the same");
        tn::WipeString(secret);
        Check(tn::DeleteGenericCredential(credName), "host side: the test credential could be deleted");
    } else {
        Check(false, "host side: SaveSecretToTarget(cred) couldn't save a test credential: " + why);
    }

    // The Secret Vault: saved, read back by its vault: ref, and deleted.
    const std::string vaultName = "contract-test-7f3a";
    if (manager.SaveSecretToTarget("vault", vaultName, "ignored", "vault-secret-1", nullptr, ref, why)) {
        Check(ref == "vault:" + vaultName, "host side: SaveSecretToTarget(vault) answers a vault: ref");
        std::string secret;
        Check(manager.ReadSavedPassword(ref, "for a test", nullptr, secret, why) && secret == "vault-secret-1",
              "host side: the Secret Vault entry saved reads back the same");
        tn::WipeString(secret);
        Check(tn::DeleteVaultSecret(vaultName), "host side: the test Secret Vault entry could be deleted");
    } else {
        Check(false, "host side: SaveSecretToTarget(vault) couldn't save a test secret: " + why);
    }

    // No file-search plugin is loaded, so the built-in search is in charge.
    Check(manager.SearchProvider().empty(), "host side: SearchProvider with no search plugin loaded");
}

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
        api->ShowErrorBanner(h, s, 0, s, s);
        api->ShowHelp(h, s, s);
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
        (void)api->SendKeyToSession(h, 12345, VK_RETURN, TN_KEY_CTRL, s);
        (void)api->SendKeyToSession(h, 12345, 'C', TN_KEY_CTRL, nullptr);
        (void)api->GetHosts(h, s, nullptr, 0);
        guarded("GetHosts", [&](char* b, size_t n) { (void)api->GetHosts(h, s, b, n); });
        guarded("SaveHosts", [&](char* b, size_t n) {
            Check(api->SaveHosts(h, s, "[]", b, n) == 0 && api->SaveHosts(h, "rdp", s, b, n) == 0,
                  "host side: SaveHosts for no plugin, or of something that isn't JSON");
        });
        guarded("AddHost", [&](char* b, size_t n) {
            Check(api->AddHost(h, s, "{}", b, n, nullptr, 0) == 0 && api->AddHost(h, "rdp", s, nullptr, 0, b, n) == 0,
                  "host side: AddHost for no plugin, or of something that isn't JSON");
        });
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
    TestHostSettingsAndSaving(manager);
    manager.UnloadAll();
}

// A listener on 127.0.0.1 that serves each connection with `serve` (a protocol's opening, then as much as the other
// end will take), so that sessions are closed and unloaded while their threads are busy with what arrives.
class Flood {
public:
    // Serves one connection until `stop` or the other end goes; `sent` counts what it sent after its opening.
    using Serve = std::function<void(SOCKET s, const std::atomic<bool>& stop, std::atomic<size_t>& sent)>;

    explicit Flood(Serve serve) : serve_(std::move(serve)) {
        WSADATA wsa;
        WSAStartup(MAKEWORD(2, 2), &wsa);
        listener_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        bind(listener_, reinterpret_cast<sockaddr*>(&a), sizeof(a));
        int len = sizeof(a);
        getsockname(listener_, reinterpret_cast<sockaddr*>(&a), &len);
        port_ = ntohs(a.sin_port);
        listen(listener_, 64);
        accepter_ = std::thread([this] { Accept(); });
    }
    ~Flood() {
        stop_ = true;
        closesocket(listener_);
        accepter_.join();
        for (std::thread& t : senders_) t.join();
        WSACleanup();
    }
    int Port() const { return port_; }
    size_t Sent() const { return sent_; }

private:
    void Accept() {
        for (;;) {
            SOCKET s = accept(listener_, nullptr, nullptr);
            if (s == INVALID_SOCKET) return;
            senders_.emplace_back([this, s] {
                serve_(s, stop_, sent_);
                closesocket(s);
            });
        }
    }
    Serve serve_;
    SOCKET listener_ = INVALID_SOCKET;
    int port_ = 0;
    std::atomic<bool> stop_{false};
    std::atomic<size_t> sent_{0};
    std::thread accepter_;
    std::vector<std::thread> senders_;
};

// Reads what has arrived without waiting, so that a server that only sends doesn't fill the other end's buffers.
void Drain(SOCKET s) {
    char ignore[4096];
    u_long pending = 0;
    while (ioctlsocket(s, FIONREAD, &pending) == 0 && pending) {
        if (recv(s, ignore, sizeof(ignore), 0) <= 0) return;
    }
}

// Waits for exactly `size` bytes (a client's part of a handshake), or false if the connection ends or stops.
bool ReadExactly(SOCKET s, size_t size, const std::atomic<bool>& stop) {
    char buffer[64];
    while (size && !stop) {
        const int got = recv(s, buffer, static_cast<int>(std::min(size, sizeof(buffer))), 0);
        if (got <= 0) return false;
        size -= static_cast<size_t>(got);
    }
    return size == 0;
}

bool SendAll(SOCKET s, const std::string& data) {
    size_t at = 0;
    while (at < data.size()) {
        const int n = send(s, data.data() + at, static_cast<int>(data.size() - at), 0);
        if (n <= 0) return false;
        at += static_cast<size_t>(n);
    }
    return true;
}

// Telnet: DO ECHO, WILL SGA, a window size request, then lines of text with colour.
void ServeTelnet(SOCKET s, const std::atomic<bool>& stop, std::atomic<size_t>& sent) {
    if (!SendAll(s, "\xff\xfd\x01\xff\xfb\x03\xff\xfd\x1f")) return;
    std::string text;
    for (int i = 0; i < 200; ++i) text += "\x1b[3" + std::to_string(i % 8) + "mline " + std::to_string(i) + "\r\n";
    while (!stop && SendAll(s, text)) {
        sent += text.size();
        Drain(s);
    }
}

// VNC (RFB 3.8, no password): the handshake, then whole-screen raw updates, each in other colours, without waiting to
// be asked, in the 32-bit format the client always sets.
void ServeVnc(SOCKET s, const std::atomic<bool>& stop, std::atomic<size_t>& sent) {
    constexpr int kW = 64, kH = 48;
    auto u16 = [](std::string& o, int v) {
        o += static_cast<char>((v >> 8) & 0xFF);
        o += static_cast<char>(v & 0xFF);
    };
    if (!SendAll(s, "RFB 003.008\n") || !ReadExactly(s, 12, stop)) return;
    if (!SendAll(s, std::string("\x01\x01", 2)) || !ReadExactly(s, 1, stop)) return;  // one type: None
    if (!SendAll(s, std::string(4, '\0')) || !ReadExactly(s, 1, stop)) return;        // signed in; ClientInit
    std::string init;
    u16(init, kW);
    u16(init, kH);
    init += std::string("\x20\x18\x00\x01\x00\xff\x00\xff\x00\xff\x10\x08\x00\x00\x00\x00", 16);
    init += std::string("\x00\x00\x00\x04", 4) + "test";
    if (!SendAll(s, init)) return;
    for (uint8_t shade = 0; !stop; ++shade) {
        std::string update("\x00\x00\x00\x01", 4);  // FramebufferUpdate, one rectangle
        u16(update, 0);
        u16(update, 0);
        u16(update, kW);
        u16(update, kH);
        update += std::string(4, '\0');  // raw
        update.append(static_cast<size_t>(kW) * kH * 4, static_cast<char>(shade));
        if (!SendAll(s, update)) return;
        sent += update.size();
        Drain(s);
    }
}

// What the stand-in host knows of one session: a call after Close (or after Unload) would be to something the real
// host has freed.
struct SessionSide {
    std::atomic<bool> closed{false};
    std::atomic<size_t> bytes{0};
    std::atomic<int> late{0};
};

void Pump(int ms) {
    const ULONGLONG end = GetTickCount64() + static_cast<ULONGLONG>(ms);
    do {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        Sleep(1);
    } while (GetTickCount64() < end);
}

// What a session test needs: the plugin, the profile (and variant) to open, settings naming the port, and the server.
struct SessionCase {
    const char* plugin;         // DLL name without .dll
    const char* profile;
    std::string (*variant)(int port);  // or nullptr
    std::string (*settings)(int port, std::string& key);  // a top-level setting holding the host, or nullptr
    Flood::Serve serve;
};

// Sessions of a plugin opened against its flood and closed at once, while connecting, and while what arrives is still
// being taken in; then some left open for Unload to close. Under AddressSanitizer a use after free in any of it stops
// the program; here, nothing may reach the host once a session is closed, and threads must not be left.
void TestSessions(const std::filesystem::path& folder, const SessionCase& c) {
    const std::filesystem::path dll = folder / (std::string(c.plugin) + ".dll");
    if (!std::filesystem::exists(dll)) return;
    const std::string label = std::string(c.plugin) + " sessions";
    g_where = label;
    const DWORD threadsBefore = ThreadCount();
    std::deque<SessionSide> sides;  // kept to the end, so that a late call is counted rather than itself a crash
    size_t opened = 0, bytes = 0, served = 0;
    {
        Flood flood(c.serve);
        std::string key;
        if (c.settings) {
            const std::string value = c.settings(flood.Port(), key);
            g_settings[key] = value;
        }
        const std::string variant = c.variant ? c.variant(flood.Port()) : std::string();
        TnHostApi host = FakeHost();
        HMODULE module = LoadLibraryW(dll.c_str());
        auto get = module ? reinterpret_cast<TnGetPluginFunction>(GetProcAddress(module, "TnGetPlugin")) : nullptr;
        const TnPlugin* p = get ? get() : nullptr;
        Check(p && p->Load && p->OpenSession && p->Load(&host, nullptr, 0), label + ": the plugin didn't load");
        if (p && p->OpenSession) {
            auto open = [&](TnSession& session) -> SessionSide* {
                SessionSide& side = sides.emplace_back();
                TnSessionIo io{&side,
                               [](void* c, const char*, size_t n) {
                                   auto* s = static_cast<SessionSide*>(c);
                                   if (s->closed) ++s->late;
                                   s->bytes += n;
                               },
                               [](void* c, int) {
                                   auto* s = static_cast<SessionSide*>(c);
                                   if (s->closed) ++s->late;
                               }};
                g_step = "OpenSession";
                if (!p->OpenSession(c.profile, c.variant ? variant.c_str() : nullptr, 80, 24, &io, &session, nullptr, 0))
                    return nullptr;
                ++opened;
                return &side;
            };
            for (int i = 0; i < 40; ++i) {
                TnSession session{};
                SessionSide* side = open(session);
                if (!side) continue;
                Pump(i % 5 * 4);  // 0: closed while still connecting
                g_step = "Write and Resize";
                if (i % 3 == 0 && session.Write) session.Write(session.self, "ls\r", 3);
                if (i % 4 == 0 && session.Resize) session.Resize(session.self, 20 + i, 5 + i % 20);
                g_step = "Close";
                session.Close(session.self);
                side->closed = true;
            }
            // Left open, for Unload to close.
            std::vector<SessionSide*> open3;
            for (int i = 0; i < 3; ++i) {
                TnSession session{};
                if (SessionSide* side = open(session)) open3.push_back(side);
            }
            Pump(30);
            g_step = "Unload with sessions open";
            p->Unload();
            for (SessionSide* side : open3) side->closed = true;
        }
        if (module) FreeLibrary(module);
        Pump(200);  // time for anything late to arrive
        g_settings.clear();
        served = flood.Sent();
    }
    int late = 0;
    for (const SessionSide& s : sides) {
        late += s.late;
        bytes += s.bytes;
    }
    Check(opened >= 40, label + ": only " + std::to_string(opened) + " of 43 opened");
    Check(served > 0, label + ": nothing was sent past the opening, so closing under load wasn't tested");
    Check(late == 0, label + ": " + std::to_string(late) + " calls to the host after a session was closed");
    DWORD threads = ThreadCount();
    for (int i = 0; i < 100 && threads > threadsBefore; ++i, threads = ThreadCount()) Sleep(20);
    Check(threads <= threadsBefore, label + ": left threads running (" + std::to_string(threadsBefore) + " -> " +
                                        std::to_string(threads) + ")");
    std::printf("ok     %s: %zu opened and closed under load, %zu bytes served, %zu shown, none heard from once closed\n",
                label.c_str(), opened, served, bytes);
}

void TestSessions(const std::filesystem::path& folder) {
    TestSessions(folder, {"telnet", "host:flood", nullptr,
                          [](int port, std::string& key) {
                              key = "telnetHosts";
                              return "[{\"name\": \"flood\", \"host\": \"127.0.0.1\", \"port\": " + std::to_string(port) + "}]";
                          },
                          ServeTelnet});
    TestSessions(folder, {"vnc", "connect", [](int port) { return "127.0.0.1::" + std::to_string(port); }, nullptr,
                          ServeVnc});
}

// The AI Agents plugin with a broken install on PATH (npm's text placeholder as openclaw.exe, and a hermes.cmd shim
// pointing at one): the "(broken install)" rows, choosing them (also once the list they came from is stale, and after
// Unload and a new Load), the settings tab, and a rescan once the stub is mended or removed. Each row's strings are
// the plugin's, alive only during the call, so the host copies them; under AddressSanitizer any use after the plugin
// cleared its list is reported.
void TestAgentsBroken(const std::filesystem::path& folder) {
    namespace fs = std::filesystem;
    const fs::path dll = folder / "agents.dll";
    if (!fs::exists(dll)) return;
    g_where = "agents broken installs";
    std::error_code ec;
    const fs::path bin = fs::temp_directory_path() / "tn_contract_agents";
    fs::remove_all(bin, ec);
    fs::create_directories(bin / "node_modules" / "hermes" / "bin", ec);
    auto write = [](const fs::path& p, const std::string& bytes) {
        std::ofstream(p, std::ios::binary).write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    };
    write(bin / "openclaw.exe", "echo \"Error: openclaw native binary not installed.\" >&2\nexit 1\n");
    write(bin / "hermes.cmd", "@ECHO off\r\n\"%~dp0node_modules\\hermes\\bin\\hermes.exe\" %*\r\n");
    std::string ne(256, '\0');  // a 16-bit program: what made Windows ask about 16-bit support
    ne[0] = 'M', ne[1] = 'Z', ne[0x3C] = 0x40, ne[0x40] = 'N', ne[0x41] = 'E';
    write(bin / "node_modules" / "hermes" / "bin" / "hermes.exe", ne);

    std::vector<wchar_t> oldPath(32767);
    const DWORD oldLen = GetEnvironmentVariableW(L"PATH", oldPath.data(), static_cast<DWORD>(oldPath.size()));
    const std::wstring was = oldLen ? std::wstring(oldPath.data(), oldLen) : std::wstring();
    SetEnvironmentVariableW(L"PATH", (bin.wstring() + L";" + was).c_str());

    struct Row {
        std::string id, label, badge;
    };
    auto menu = [](const TnPlugin& p) {
        std::vector<Row> rows;
        p.SectionMenu("AI Agents", &rows, [](void* c, const TnMenuItem* item) {
            if (item && item->id && item->label)
                static_cast<std::vector<Row>*>(c)->push_back({item->id, item->label, item->badge ? item->badge : ""});
        });
        return rows;
    };
    auto has = [](const std::vector<Row>& rows, const std::string& id) {
        return std::any_of(rows.begin(), rows.end(), [&](const Row& r) { return r.id == id; });
    };
    auto tabText = [](const TnPlugin& p) {
        std::string all;
        p.GetSettingsTab(&all, [](void* c, const TnSettingsTab* t) {
            auto* s = static_cast<std::string*>(c);
            for (size_t i = 0; t && i < t->itemCount; ++i)
                *s += std::string(t->items[i].label) + "=" + (t->items[i].value ? t->items[i].value : "") + "\n";
        });
        return all;
    };

    TnHostApi host = FakeHost();
    for (int cycle = 0; cycle < 4; ++cycle) {
        HMODULE module = LoadLibraryW(dll.c_str());
        auto get = module ? reinterpret_cast<TnGetPluginFunction>(GetProcAddress(module, "TnGetPlugin")) : nullptr;
        const TnPlugin* p = get ? get() : nullptr;
        g_step = "Load";
        if (!p || !p->Load || !p->SectionMenu || !p->MenuItemChosen || !p->GetSettingsTab || !p->Load(&host, nullptr, 0)) {
            Check(false, "agents broken installs: the plugin didn't load, or lacks SectionMenu/MenuItemChosen/GetSettingsTab");
            if (module) FreeLibrary(module);
            break;
        }
        // Chosen before any menu was built since Load: the list may be empty, or rebuilt; either way nothing stale.
        g_step = "MenuItemChosen before SectionMenu";
        p->MenuItemChosen("broken:openclaw");

        g_step = "SectionMenu";
        std::vector<Row> rows = menu(*p);
        // A working Hermes installed on this computer, in a folder searched after the stand-in's, is rightly preferred
        // to the broken shim: the shim's checks are then skipped.
        bool realHermes = false;
        if (p->Profiles)
            p->Profiles(&realHermes, [](void* c, const TnProfile* prof) {
                if (prof && prof->id && std::string(prof->id) == "native:hermes") *static_cast<bool*>(c) = true;
            });
        if (realHermes && cycle == 0)
            std::printf("note   agents broken installs: a working Hermes is installed here, so the broken shim isn't listed; its checks are skipped\n");
        Check(has(rows, "broken:openclaw"), "agents broken installs: no broken:openclaw row for a text stub openclaw.exe");
        Check(realHermes || has(rows, "broken:hermes"),
              "agents broken installs: no broken:hermes row for a shim pointing at a 16-bit program");
        for (const Row& r : rows)
            if (r.id.rfind("broken:", 0) == 0)
                Check(r.label.find("(broken install)") != std::string::npos && r.badge == "fix",
                      "agents broken installs: the row " + r.id + " is labelled \"" + r.label + "\" [" + r.badge + "]");
        Check(std::count_if(rows.begin(), rows.end(), [](const Row& r) { return r.id == "broken:openclaw"; }) <= 1,
              "agents broken installs: broken:openclaw listed twice");

        g_step = "MenuItemChosen";
        g_banners.clear();
        p->MenuItemChosen("broken:openclaw");
        Check(g_banners.size() == 1 && g_banners[0].find("OpenClaw cannot start") != std::string::npos &&
                  g_banners[0].find((bin / "openclaw.exe").string()) != std::string::npos &&
                  g_banners[0].find("Error: openclaw native binary not installed.") != std::string::npos,
              "agents broken installs: choosing broken:openclaw didn't say what is wrong and where" +
                  (g_banners.empty() ? std::string() : " (said \"" + g_banners.back() + "\")"));
        g_banners.clear();
        p->MenuItemChosen("broken:hermes");
        Check(realHermes || (g_banners.size() == 1 && g_banners[0].find("hermes.exe") != std::string::npos &&
                             g_banners[0].find("Not a valid 32/64-bit Windows executable") != std::string::npos),
              "agents broken installs: choosing broken:hermes didn't name the program the shim points at");
        g_banners.clear();
        const std::string longId = "broken:" + std::string(70000, 'q');
        for (const char* junk : {"broken:", "broken:nonsense", "broken:OPENCLAW", "broken:openclaw\n", "broken",
                                 "Broken:openclaw", longId.c_str()})
            p->MenuItemChosen(junk);
        Check(g_banners.empty(), "agents broken installs: a junk broken: id showed a banner");

        g_step = "GetSettingsTab";
        const std::string tab = tabText(*p);
        Check(tab.find("Broken: OpenClaw=") != std::string::npos &&
                  (realHermes || tab.find("Broken: Hermes=") != std::string::npos),
              "agents broken installs: the settings tab doesn't list both broken agents");

        // Mended (openclaw becomes a real program: this test's own copy) and gone (hermes' target removed), then
        // the old ids chosen again, from a list that no longer has them.
        g_step = "rescan after mending";
        if (cycle == 2) {
            wchar_t self[MAX_PATH] = L"";
            GetModuleFileNameW(nullptr, self, MAX_PATH);
            fs::copy_file(self, bin / "openclaw.exe", fs::copy_options::overwrite_existing, ec);
            fs::remove(bin / "node_modules" / "hermes" / "bin" / "hermes.exe", ec);
            if (p->RunSettingsAction) Check(p->RunSettingsAction("rescan", nullptr) == 1, "agents broken installs: rescan");
            rows = menu(*p);
            Check(!has(rows, "broken:openclaw") && !has(rows, "broken:hermes"),
                  "agents broken installs: mended or removed installs are still listed as broken");
            Check(tabText(*p).find("Broken:") == std::string::npos,
                  "agents broken installs: the settings tab still lists a mended install");
            g_banners.clear();
            p->MenuItemChosen("broken:openclaw");
            p->MenuItemChosen("broken:hermes");
            Check(g_banners.empty(), "agents broken installs: a stale broken: id showed a banner after the rescan");
            // Broken again for the last round.
            write(bin / "openclaw.exe", "echo \"Error: openclaw native binary not installed.\" >&2\nexit 1\n");
            write(bin / "node_modules" / "hermes" / "bin" / "hermes.exe", ne);
        }
        g_step = "Unload";
        p->Unload();
        FreeLibrary(module);
    }
    SetEnvironmentVariableW(L"PATH", was.empty() ? nullptr : was.c_str());
    fs::remove_all(bin, ec);
    g_banners.clear();
    std::printf("ok     agents: broken installs listed, explained, mended and chosen when stale, over 4 loads\n");
}

// A plugin that lets exceptions out: Termi-nous goes on, says so and logs it.
void TestThrowingPlugin(const std::filesystem::path& probeFolder) {
    const auto logged = [](const std::string& text) {
        std::ifstream in(tn::ErrorLogPath(), std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()).find(text) != std::string::npos;
    };
    FakePluginHost fake;
    {
        SetEnvironmentVariableA("TN_PROBE_FAULT", "throw");
        tn::PluginManager manager(fake);
        manager.LoadFolder(probeFolder, {});
        std::string why, ref;
        tn::PluginManager::SettingsTab tab;
        Check(manager.RunCommand("probe.anything"), "throwing plugin: RunCommand");
        Check(!fake.said.empty() && fake.said.back().find("probe broke") != std::string::npos,
              "throwing plugin: a command that broke is said, with why");
        fake.said.clear();
        Check(!manager.RunSettingsAction("probe", "refresh", nullptr) && fake.said.size() == 1, "throwing plugin: RunSettingsAction");
        (void)manager.GetSettingsTab("probe", tab);
        (void)manager.ListSaveTargets();
        Check(!manager.SaveSecretToTarget("probe-target", "web", "ops", "pw", nullptr, ref, why) &&
                  why.find("probe broke") != std::string::npos,
              "throwing plugin: SaveSecretToTarget says why: " + why);
        Check(manager.CanUnload("probe", why), "throwing plugin: one that can't say can still be unloaded");
        Check(manager.Unload("probe", why) && !manager.Find("probe")->loaded, "throwing plugin: Unload");
        Check(logged("The probe plugin had an unexpected error, running a command: probe broke"), "throwing plugin: in the error log");
    }
    SetEnvironmentVariableA("TN_PROBE_FAULT", "throw-load");
    tn::PluginManager manager(fake);
    manager.LoadFolder(probeFolder, {});
    const auto* entry = manager.Find("probe");
    Check(entry && !entry->loaded && entry->problem.find("probe broke") != std::string::npos, "throwing plugin: Load says why");
    SetEnvironmentVariableA("TN_PROBE_FAULT", nullptr);

    // A file that isn't a program at all.
    const std::filesystem::path folder = std::filesystem::temp_directory_path() / "tn_broken_plugins";
    std::filesystem::create_directories(folder);
    { std::ofstream(folder / "broken.dll") << "not a program"; }
    tn::PluginManager other(fake);
    other.LoadFolder(folder, {});
    entry = other.Find("broken");
    Check(entry && !entry->loaded && entry->problem.find("couldn't load broken.dll") != std::string::npos,
          "a broken plugin file is listed, with why: " + (entry ? entry->problem : "(missing)"));
    std::error_code ec;
    std::filesystem::remove_all(folder, ec);
}

// What must not happen under a plugin's feet: its code going while a call into it, or a box over Termi-nous, is still
// open. And a session that ends before OpenSession returns stays ended.
void TestLifetimes(const std::filesystem::path& probeFolder) {
    struct Unloading : FakePluginHost {
        tn::PluginManager* manager = nullptr;
        bool unloaded = false;
        std::string why;
        void ShowBanner(const std::string& text, int milliseconds) override {
            FakePluginHost::ShowBanner(text, milliseconds);
            unloaded = manager->Unload("probe", why);
        }
    } fake;
    tn::PluginManager manager(fake);
    fake.manager = &manager;
    manager.LoadFolder(probeFolder, {});

    tn::Profile profile;
    profile.type = tn::ProfileType::Plugin;
    profile.plugin = "probe";
    profile.pluginProfile = "ends";
    int code = -1;
    auto session = manager.CreateSession(profile, [](const char*, size_t) {}, [&](int c) { code = c; });
    std::string why;
    Check(session && session->Start(80, 24, &why) && code == 7, "lifetimes: the probe's session starts, and ends at once");
    Check(session && !session->IsAlive() && session->ExitCode() == 7, "lifetimes: a session that ended as it started is over");
    session.reset();

    Check(manager.RunCommand("probe.banner") && !fake.said.empty(), "lifetimes: the probe's command says something");
    Check(!fake.unloaded && !fake.why.empty() && manager.Find("probe")->loaded, "lifetimes: a plugin isn't unloaded during a call into it");

    const HWND box = CreateWindowExW(0, L"TermiNousContractTestMain", L"box", WS_POPUP, 0, 0, 10, 10, g_main, nullptr,
                                     GetModuleHandleW(nullptr), nullptr);
    ShowWindow(box, SW_SHOWNOACTIVATE);
    why.clear();
    Check(manager.CanUnload("probe", why), "lifetimes: a window that isn't modal doesn't keep a plugin: " + why);
    EnableWindow(g_main, FALSE);  // as a modal box does with its owner
    Check(!manager.Unload("probe", why) && !why.empty(), "lifetimes: a plugin isn't unloaded while a modal box is open");
    EnableWindow(g_main, TRUE);
    DestroyWindow(box);
    Check(manager.Unload("probe", why) && !manager.Find("probe")->loaded, "lifetimes: and is once it has closed");
}

// Runs this program on the probe plugin alone with TN_PROBE_FAULT set: its exit code, and what it printed.
int RunFaulty(const std::filesystem::path& self, const std::filesystem::path& folder, const char* fault, std::string& out) {
    SetEnvironmentVariableA("TN_PROBE_FAULT", fault);
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE read = nullptr, write = nullptr;
    CreatePipe(&read, &write, &sa, 0);
    SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si{sizeof(si)};
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = si.hStdError = write;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    std::wstring cmd = L"\"" + self.wstring() + L"\" \"" + folder.wstring() + L"\"";
    PROCESS_INFORMATION pi{};
    const BOOL started = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr,
                                        &si, &pi);
    SetEnvironmentVariableA("TN_PROBE_FAULT", nullptr);
    CloseHandle(write);
    if (!started) {
        CloseHandle(read);
        return -1;
    }
    char buffer[4096];
    DWORD got = 0;
    while (ReadFile(read, buffer, sizeof(buffer), &got, nullptr) && got) out.append(buffer, got);
    CloseHandle(read);
    WaitForSingleObject(pi.hProcess, 120000);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return static_cast<int>(code);
}

int SelfTest(const std::filesystem::path& self, const std::filesystem::path& here) {
    struct Case {
        const char* fault;
        const char* expected;
    };
    std::vector<Case> cases = {{"overrun", "wrote past"},
                               {"no-nul", "left no NUL"},
                               {"handle", "handles grew"},
                               {"window", "left its windows behind"},
                               {"thread", "left threads running"},
                               {"untitled", "GetSettingsTab returned a tab with no title"},
                               {"refover", "SaveSecret wrote past its ref buffer"},
#if defined(__SANITIZE_ADDRESS__)
                               {"null", "AddressSanitizer: access-violation"}};  // its report comes first
#else
                               {"null", "crashed in RunCommand"}};
#endif
#if defined(_DEBUG) && !defined(__SANITIZE_ADDRESS__)
    cases.push_back({"leak", "left allocated"});
#endif
    for (const Case& c : cases) {
        std::string out;
        const int code = RunFaulty(self, here / "test_plugins", c.fault, out);
        Check(code != 0, std::string("self-test: a probe plugin with the fault '") + c.fault + "' passed");
        Check(out.find(c.expected) != std::string::npos,
              std::string("self-test: the fault '") + c.fault + "' wasn't reported as \"" + c.expected + "\":\n" + out);
        if (code != 0 && out.find(c.expected) != std::string::npos)
            std::printf("ok     caught: %-8s (%s)\n", c.fault, c.expected);
    }
    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}

}  // namespace

int main(int argc, char** argv) {
#ifdef _DEBUG
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);
    // The blocks a plugin leaves behind (_CrtMemDumpAllObjectsSince) are warnings: shown too, not only to a debugger.
    _CrtSetReportMode(_CRT_WARN, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_WARN, _CRTDBG_FILE_STDERR);
#endif
    // No error boxes from Windows for a DLL that can't be loaded: the test says so instead.
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX | SEM_NOGPFAULTERRORBOX);
    SetUnhandledExceptionFilter(ReportCrash);
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    // Not the user's error log.
    const std::filesystem::path log = std::filesystem::temp_directory_path() / L"tn_contract_tests_errors.log";
    if (GetEnvironmentVariableW(L"TN_ERROR_LOG", nullptr, 0) == 0) {
        std::error_code none;
        std::filesystem::remove(log, none);
        SetEnvironmentVariableW(L"TN_ERROR_LOG", log.c_str());
    }
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    const std::filesystem::path here = std::filesystem::path(self).parent_path();
    if (argc > 1 && std::strcmp(argv[1], "--self-test") == 0) return SelfTest(self, here);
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
    TestSessions(folder);
    TestAgentsBroken(folder);
    TestHostSide(here / "test_plugins");
    std::printf("ok     host side (PluginManager, through the probe plugin)\n");
    TestThrowingPlugin(here / "test_plugins");
    std::printf("ok     plugins that throw or can't be loaded\n");
    TestLifetimes(here / "test_plugins");
    std::printf("ok     plugins and their sessions ending at awkward moments\n");
    DestroyWindow(g_main);
    std::printf("%d plugins, %d checks, %d failed\n", plugins, g_checks, g_failures);
    return g_failures ? 1 : 0;
}
