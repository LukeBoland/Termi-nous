// The DOSBox plugin: DOSBox, DOSBox-X and DOSBox Staging as sessions in a DOSBox tab. DOSBox's window is shown in
// the session's pane (Termi-nous can pop it out and back); without that, it is a window of its own tied to the tab.
// Closing the tab closes DOSBox, and the session ends when DOSBox does. A folder (or a saved game's folder) is mounted
// as C:, with startup commands.
#include <algorithm>
#include <atomic>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "../FolderKit.h"
#include "../PluginKit.h"
#include "DialogKit.h"
#include "DosBox.h"
#include "Utf.h"
#include "GuardedProc.h"

namespace {

using namespace tn;
using namespace tn::dosbox;

constexpr char kSection[] = "DOSBox";
constexpr uint32_t kColor = 0x8B5A2B;
constexpr char kChoose[] = "?choose";

struct Emulator {
    std::string id, name;
    std::wstring exe;
};

std::vector<Emulator> g_emulators;
std::vector<Game> g_games;
std::vector<std::string> g_recent;
bool g_embed = true;  // DOSBox's window in its pane, unless "dosbox": {"embed": false}
std::vector<std::string> g_profileIds, g_profileNames;  // kept alive for Profiles

std::wstring Expand(const wchar_t* s) {
    wchar_t buf[32768];
    const DWORD n = ExpandEnvironmentStringsW(s, buf, 32768);
    return n > 0 && n <= 32768 ? std::wstring(buf) : std::wstring();
}

bool IsFile(const std::wstring& p) {
    const DWORD a = GetFileAttributesW(p.c_str());
    return !p.empty() && a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

bool IsFolder(const std::string& p) {
    const DWORD a = GetFileAttributesW(Utf8ToWide(p).c_str());
    return !p.empty() && a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

// Where installers put each one, and what Windows' list of installed programs says.
void FindEmulators() {
    g_emulators.clear();
    auto add = [&](const char* id, const char* name, const std::wstring& exe) {
        if (!IsFile(exe)) return;
        for (const Emulator& e : g_emulators)
            if (e.id == id) return;
        g_emulators.push_back({id, name, exe});
    };
    for (const wchar_t* p : {L"%LOCALAPPDATA%\\Programs\\DOSBox Staging\\dosbox.exe", L"%ProgramFiles%\\DOSBox Staging\\dosbox.exe",
                             L"%ProgramFiles%\\DOSBox-Staging\\dosbox.exe"})
        add("staging", "DOSBox Staging", Expand(p));
    for (const wchar_t* p : {L"%ProgramFiles%\\DOSBox-X\\dosbox-x.exe", L"%SystemDrive%\\DOSBox-X\\dosbox-x.exe",
                             L"%LOCALAPPDATA%\\Programs\\DOSBox-X\\dosbox-x.exe"})
        add("x", "DOSBox-X", Expand(p));
    for (const wchar_t* p : {L"%ProgramFiles(x86)%\\DOSBox-0.74-3\\DOSBox.exe", L"%ProgramFiles(x86)%\\DOSBox-0.74\\DOSBox.exe",
                             L"%ProgramFiles%\\DOSBox-0.74-3\\DOSBox.exe"})
        add("dosbox", "DOSBox", Expand(p));
    // Installed elsewhere: the uninstall entries point at them.
    for (HKEY root : {HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER}) {
        for (const wchar_t* path : {L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall",
                                    L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall"}) {
            HKEY key = nullptr;
            if (RegOpenKeyExW(root, path, 0, KEY_READ, &key) != ERROR_SUCCESS) continue;
            wchar_t sub[256];
            for (DWORD i = 0;; ++i) {
                DWORD len = 256;
                if (RegEnumKeyExW(key, i, sub, &len, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
                wchar_t name[256] = {}, icon[MAX_PATH] = {};
                DWORD size = sizeof(name);
                if (RegGetValueW(key, sub, L"DisplayName", RRF_RT_REG_SZ, nullptr, name, &size) != ERROR_SUCCESS) continue;
                const std::wstring display = name;
                if (display.find(L"DOSBox") == std::wstring::npos) continue;
                size = sizeof(icon);
                if (RegGetValueW(key, sub, L"DisplayIcon", RRF_RT_REG_SZ, nullptr, icon, &size) != ERROR_SUCCESS) continue;
                std::wstring exe = icon;
                const size_t comma = exe.rfind(L',');
                if (comma != std::wstring::npos) exe = exe.substr(0, comma);
                if (exe.size() > 1 && exe.front() == L'"') exe = exe.substr(1, exe.find(L'"', 1) - 1);
                // Any program can write an entry whose name says DOSBox: only a dosbox*.exe it points at is taken.
                const size_t slash = exe.find_last_of(L"\\/");
                const std::wstring file = slash == std::wstring::npos ? exe : exe.substr(slash + 1);
                if (file.size() < 10 || _wcsnicmp(file.c_str(), L"dosbox", 6) != 0 ||
                    _wcsicmp(file.c_str() + file.size() - 4, L".exe") != 0)
                    continue;
                if (display.find(L"Staging") != std::wstring::npos) add("staging", "DOSBox Staging", exe);
                else if (display.find(L"DOSBox-X") != std::wstring::npos) add("x", "DOSBox-X", exe);
                else add("dosbox", "DOSBox", exe);
            }
            RegCloseKey(key);
        }
    }
    // And on the PATH, if it is nowhere else.
    wchar_t found[MAX_PATH];
    if (SearchPathW(nullptr, L"dosbox-x", L".exe", MAX_PATH, found, nullptr)) add("x", "DOSBox-X", found);
    if (SearchPathW(nullptr, L"dosbox", L".exe", MAX_PATH, found, nullptr)) add("dosbox", "DOSBox", found);
}

const Emulator* EmulatorFor(const std::string& id) {
    for (const Emulator& e : g_emulators)
        if (e.id == id) return &e;
    return id.empty() && !g_emulators.empty() ? &g_emulators.front() : nullptr;
}

void ReadSettings(bool tell) {
    const Json j = plugin::Setting("dosbox");
    std::vector<std::string> warnings;
    // Ones named in settings come first, so that they are the default.
    std::vector<Emulator> custom;
    for (const CustomEmulator& c : ParseEmulators(j["emulators"], &warnings)) {
        const std::wstring exe = Expand(Utf8ToWide(c.path).c_str());
        if (IsFile(exe)) custom.push_back({c.id, c.name, exe});
        else warnings.push_back("DOSBox emulator " + c.id + " wasn't found at " + c.path);
    }
    for (const Emulator& e : g_emulators)
        if (std::none_of(custom.begin(), custom.end(), [&](const Emulator& c) { return c.id == e.id; })) custom.push_back(e);
    g_emulators = custom;
    g_games = ParseGames(j["games"], &warnings);
    g_embed = j["embed"].asBool(true);
    g_recent.clear();
    for (size_t i = 0; j["recentFolders"].isArray() && i < j["recentFolders"].size(); ++i)
        g_recent.push_back(j["recentFolders"].at(i).asString());
    if (tell) plugin::Warn(warnings);
}

// Changes one key of "dosbox", keeping the rest (such as games written by hand) as it is.
void SaveKey(const char* key, const Json& value) {
    Json j = plugin::Setting("dosbox");
    if (!j.isObject()) j = Json::MakeObject();
    j.set(key, value);
    std::string error;
    if (!plugin::SaveSetting("dosbox", j, &error)) plugin::ErrorBanner("The DOSBox settings couldn't be saved: " + error, 6000, kHelpSettingsFile);
}

void SaveRecent() {
    Json list = Json::MakeArray();
    for (const std::string& f : g_recent) list.push(f);
    SaveKey("recentFolders", list);
}

// --- Sessions

// DOSBox in its own window, tied to a pane.
struct Running {
    TnSessionIo io{};
    HANDLE process = nullptr, job = nullptr, stop = nullptr;
    DWORD pid = 0;
    std::mutex mutex;
    bool closing = false;  // once set, the pane is told nothing more
    std::thread waiter;
    UINT_PTR embedTimer = 0;  // looking for its window, to show it in the pane
    ULONGLONG started = 0;
};
std::set<Running*> g_running;
std::map<UINT_PTR, Running*> g_embedTimers;

// Its main window: at the top, owned by no other, and either SDL's (SDL_app, or SDLParent in DOSBox-X), sized, even
// while it is still hidden, or else any visible one.
HWND MainWindowOf(DWORD pid) {
    struct Find {
        DWORD pid;
        HWND sdl = nullptr, visible = nullptr;
    } find{pid};
    EnumWindows(
        [](HWND w, LPARAM l) -> BOOL {
            auto* f = reinterpret_cast<Find*>(l);
            DWORD owner = 0;
            GetWindowThreadProcessId(w, &owner);
            if (owner != f->pid || GetWindow(w, GW_OWNER)) return TRUE;
            wchar_t cls[64] = {};
            GetClassNameW(w, cls, 64);
            RECT r{};
            GetWindowRect(w, &r);
            if ((wcscmp(cls, L"SDL_app") == 0 || wcscmp(cls, L"SDLParent") == 0) && r.right - r.left >= 50 && !f->sdl)
                f->sdl = w;
            if (IsWindowVisible(w) && !f->visible) f->visible = w;
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&find));
    return find.sdl ? find.sdl : find.visible;
}

void StopLooking(Running* r) {
    if (!r->embedTimer) return;
    KillTimer(nullptr, r->embedTimer);
    g_embedTimers.erase(r->embedTimer);
    r->embedTimer = 0;
}

// Until its window appears: then Termi-nous shows it in the pane.
void CALLBACK LookForWindow(HWND, UINT, UINT_PTR id, DWORD) {
    const auto it = g_embedTimers.find(id);
    if (it == g_embedTimers.end() || !plugin::Host()) {
        KillTimer(nullptr, id);
        return;
    }
    Running* r = it->second;
    if (HWND window = MainWindowOf(r->pid)) {
        StopLooking(r);
        plugin::Host()->EmbedWindow(plugin::Host()->host, r->io.context, window);
    } else if (GetTickCount64() - r->started > 20000) {
        StopLooking(r);  // it stays a window of its own
    }
    if (r->embedTimer == 0) {
        // Started hidden, so that it shows nowhere but the pane: if that didn't happen, it shows as itself.
        if (HWND window = MainWindowOf(r->pid); window && !IsWindowVisible(window) && !GetParent(window))
            ShowWindow(window, SW_SHOW);
    }
}

// Waits for a process to end, answering messages meanwhile: its window may be a child of the terminal's, and may need
// an answer from this thread to close.
bool WaitAnswering(HANDLE process, DWORD ms) {
    const ULONGLONG until = GetTickCount64() + ms;
    for (;;) {
        const ULONGLONG now = GetTickCount64();
        if (now >= until) return WaitForSingleObject(process, 0) == WAIT_OBJECT_0;
        const DWORD got = MsgWaitForMultipleObjects(1, &process, FALSE, static_cast<DWORD>(until - now), QS_SENDMESSAGE);
        if (got == WAIT_OBJECT_0) return true;
        if (got == WAIT_TIMEOUT) return false;
        MSG msg;
        PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);  // runs what was sent
    }
}

void Say(Running* r, const std::string& text) {
    std::lock_guard<std::mutex> lock(r->mutex);
    if (!r->closing) r->io.Output(r->io.context, text.data(), text.size());
}

// Brings the process's window forward, when it is one of its own (popped out, or never shown in the pane).
void BringForward(DWORD pid) {
    struct Find {
        DWORD pid;
        HWND found = nullptr;
    } find{pid};
    EnumWindows(
        [](HWND w, LPARAM l) -> BOOL {
            auto* f = reinterpret_cast<Find*>(l);
            DWORD owner = 0;
            GetWindowThreadProcessId(w, &owner);
            if (owner != f->pid || !IsWindowVisible(w) || GetWindow(w, GW_OWNER)) return TRUE;
            f->found = w;
            return FALSE;
        },
        reinterpret_cast<LPARAM>(&find));
    if (!find.found) return;
    if (IsIconic(find.found)) ShowWindow(find.found, SW_RESTORE);
    SetForegroundWindow(find.found);
}

void CloseWindowsOf(DWORD pid) {
    EnumWindows(
        [](HWND w, LPARAM l) -> BOOL {
            DWORD owner = 0;
            GetWindowThreadProcessId(w, &owner);
            if (owner == static_cast<DWORD>(l)) PostMessageW(w, WM_CLOSE, 0, 0);
            return TRUE;
        },
        static_cast<LPARAM>(pid));
}

int Start(const Emulator& emulator, const std::string& folder, const std::string& conf, const std::vector<Mount>& mounts,
          const std::vector<std::string>& commands, bool exitAfter, const TnSessionIo* io, TnSession* out, char* error,
          size_t errorSize) {
    if (!IsFolder(folder)) {
        plugin::CopyOut("The folder " + folder + " isn't there.", error, errorSize);
        return 0;
    }
    std::wstring cmd = L"\"" + emulator.exe + L"\" ";
    // No console window beside it (the original DOSBox then writes stdout.txt and stderr.txt where it starts, so it
    // starts in a folder of its own rather than the game's), and no DOSBox-X asking for a folder on its first run.
    std::wstring startIn = Utf8ToWide(folder);
    if (emulator.id == "staging") cmd += L"--noconsole ";
    if (emulator.id == "x") cmd += L"-nopromptfolder -set \"sdl output=opengl\" ";
    if (emulator.id == "dosbox") {
        cmd += L"-noconsole ";
        wchar_t temp[MAX_PATH + 1] = {};
        if (GetTempPathW(MAX_PATH + 1, temp)) {
            startIn = std::wstring(temp) + L"Termi-nous DOSBox";
            CreateDirectoryW(startIn.c_str(), nullptr);
        }
    }
    // The original DOSBox draws its screen at its own size in the corner of a bigger window, so in a pane it is told
    // to draw through OpenGL at about the pane's size. Naming any settings file means it reads only those, so its own
    // comes first, then the game's (in DosBoxArguments), then this, which changes only how it draws.
    std::wstring fitArgs;
    if (emulator.id == "dosbox" && g_embed && startIn != Utf8ToWide(folder)) {
        RECT client{};
        GetClientRect(plugin::MainWindow(), &client);
        const long w = std::max(320L, client.right - 12), h = std::max(200L, client.bottom - 36);
        const std::wstring fit = startIn + L"\\fit.conf";
        const std::string text = "[sdl]\r\noutput=opengl\r\nwindowresolution=" + std::to_string(w) + "x" +
                                 std::to_string(h) + "\r\n[render]\r\naspect=false\r\n";
        HANDLE f = CreateFileW(fit.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            WriteFile(f, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
            CloseHandle(f);
            const std::wstring own = Expand(L"%LOCALAPPDATA%\\DOSBox\\dosbox-0.74-3.conf");
            if (IsFile(own)) cmd += L"-conf \"" + own + L"\" ";
            fitArgs = L" -conf \"" + fit + L"\"";
        }
    }
    cmd += Utf8ToWide(DosBoxArguments(folder, conf, mounts, commands, exitAfter)) + fitArgs;
    // DOSBox and DOSBox-X (SDL 1.2) don't start hidden; this puts their window over Termi-nous's until it is in the
    // pane, rather than on whichever monitor SDL picks.
    std::wstring environment;
    {
        RECT r{};
        GetWindowRect(plugin::MainWindow(), &r);
        const std::wstring pos = L"SDL_VIDEO_WINDOW_POS=" + std::to_wstring(r.left + 40) + L"," + std::to_wstring(r.top + 40);
        if (LPWCH block = GetEnvironmentStringsW()) {
            for (const wchar_t* v = block; *v; v += wcslen(v) + 1)
                if (_wcsnicmp(v, L"SDL_VIDEO_WINDOW_POS=", 21) != 0) environment.append(v).push_back(L'\0');
            FreeEnvironmentStringsW(block);
        }
        environment.append(pos).push_back(L'\0');
        // The original DOSBox's SDL 1.2 reads the keyboard through DirectInput, which a window inside another never
        // gets; its windib driver reads it from the window's own messages, so it takes keys in the pane.
        wchar_t driver[64] = L"";
        if (emulator.id == "dosbox" && GetEnvironmentVariableW(L"SDL_VIDEODRIVER", driver, 64) == 0)
            environment.append(L"SDL_VIDEODRIVER=windib").push_back(L'\0');
        environment.push_back(L'\0');
    }
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    if (g_embed) {
        // Its window starts hidden, and shows only once it is in the pane (or by itself, if it can't be put there).
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
    }
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT,
                        environment.data(), startIn.c_str(), &si, &pi)) {
        plugin::CopyOut(emulator.name + " couldn't be started.", error, errorSize);
        return 0;
    }
    auto* r = new Running;
    r->io = *io;
    r->process = pi.hProcess;
    r->pid = pi.dwProcessId;
    r->job = plugin::MakeKillJob();  // closing Termi-nous closes DOSBox too
    if (r->job) AssignProcessToJobObject(r->job, pi.hProcess);
    r->stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    AllowSetForegroundWindow(pi.dwProcessId);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    g_running.insert(r);
    r->started = GetTickCount64();
    if (g_embed) {
        Say(r, "\x1b[90mStarting " + emulator.name + " with " + folder + " as C:...\r\n"
               "If its window is popped out, press Enter here to bring it to the front.\x1b[0m\r\n");
        r->embedTimer = SetTimer(nullptr, 0, 150, [](HWND w, UINT m, UINT_PTR id, DWORD t) {
            Guarded("Looking for DOSBox's window", [&] { LookForWindow(w, m, id, t); });
        });
        if (r->embedTimer) g_embedTimers[r->embedTimer] = r;
    } else {
        Say(r, "\x1b[90m" + emulator.name + " is running in its own window, with " + folder +
                   " as C:.\r\nPress Enter here to bring it to the front. Closing this tab closes it.\x1b[0m\r\n");
    }
    r->waiter = std::thread([r] {
        HANDLE waits[] = {r->process, r->stop};
        if (WaitForMultipleObjects(2, waits, FALSE, INFINITE) != WAIT_OBJECT_0) return;  // closed from here
        DWORD code = 0;
        GetExitCodeProcess(r->process, &code);
        std::lock_guard<std::mutex> lock(r->mutex);
        if (r->closing) return;
        r->io.Exited(r->io.context, static_cast<int>(code));  // Termi-nous says that it has ended
    });
    out->self = r;
    out->Write = [](void* self, const char* data, size_t size) {
        auto* r = static_cast<Running*>(self);
        if (std::string(data, size).find('\r') != std::string::npos) BringForward(r->pid);
    };
    out->Resize = [](void*, int, int) {};
    out->Close = [](void* self) {
        auto* r = static_cast<Running*>(self);
        {
            std::lock_guard<std::mutex> lock(r->mutex);
            r->closing = true;
        }
        StopLooking(r);
        // Asked to close first, so that it can let go of what it has open; ended if it doesn't.
        if (WaitForSingleObject(r->process, 0) == WAIT_TIMEOUT) {
            CloseWindowsOf(r->pid);
            if (!WaitAnswering(r->process, 2000)) TerminateProcess(r->process, 1);
        }
        SetEvent(r->stop);
        if (r->waiter.joinable()) r->waiter.join();
        for (HANDLE h : {r->process, r->job, r->stop})
            if (h) CloseHandle(h);
        g_running.erase(r);
        delete r;
    };
    return 1;
}

// --- Adding a game

bool AddGameDialog(HWND owner, Game& game) {
    enum : WORD { kIdName = 100, kIdFolder, kIdBrowse, kIdCommands, kIdExit };
    struct Box {
        Game game;
        static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
            if (msg == WM_INITDIALOG) {
                SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
                CenterOnOwner(hwnd);
                return TRUE;
            }
            auto* self = reinterpret_cast<Box*>(GetWindowLongPtrW(hwnd, DWLP_USER));
            if (!self || msg != WM_COMMAND) return FALSE;
            switch (LOWORD(wParam)) {
                case kIdBrowse: {
                    std::wstring folder;
                    if (plugin::PickFolder(hwnd, L"The game's folder, which becomes C:", folder)) {
                        SetDlgItemTextW(hwnd, kIdFolder, folder.c_str());
                        if (GetText(hwnd, kIdName).empty()) {
                            const size_t slash = folder.find_last_of(L'\\');
                            SetDlgItemTextW(hwnd, kIdName, folder.substr(slash == std::wstring::npos ? 0 : slash + 1).c_str());
                        }
                    }
                    return TRUE;
                }
                case IDOK: {
                    Json j = Json::MakeObject(), commands = Json::MakeArray();
                    j.set("name", GetText(hwnd, kIdName));
                    j.set("folder", GetText(hwnd, kIdFolder));
                    // Commands one after another, separated by semicolons.
                    std::string all = GetText(hwnd, kIdCommands), part;
                    for (size_t i = 0; i <= all.size(); ++i) {
                        if (i == all.size() || all[i] == ';') {
                            while (!part.empty() && part.front() == ' ') part.erase(0, 1);
                            while (!part.empty() && part.back() == ' ') part.pop_back();
                            if (!part.empty()) commands.push(part);
                            part.clear();
                        } else {
                            part += all[i];
                        }
                    }
                    j.set("commands", commands);
                    j.set("exitAfter", IsDlgButtonChecked(hwnd, kIdExit) == BST_CHECKED);
                    Json list = Json::MakeArray();
                    list.push(j);
                    std::vector<std::string> warnings;
                    const auto games = ParseGames(list, &warnings);
                    std::string problem = warnings.empty() ? "" : warnings.front();
                    if (problem.empty() && !IsFolder(games.front().folder)) problem = "That folder isn't there.";
                    for (const Game& g : g_games)
                        if (problem.empty() && g.name == games.front().name) problem = "There is already a game called " + g.name + ".";
                    if (!problem.empty()) {
                        ErrorBox(hwnd, Utf8ToWide(problem), HelpAt{"Each game"});
                        return TRUE;
                    }
                    self->game = games.front();
                    EndDialog(hwnd, IDOK);
                    return TRUE;
                }
                case IDCANCEL: EndDialog(hwnd, IDCANCEL); return TRUE;
            }
            return FALSE;
        }
    } box;
    TemplateBuilder t(L"Add a DOSBox Game", WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME, 0, 0, 260, 128);
    t.Add(kStatic, L"&Folder (C:):", kNoId, SS_LEFT, 8, 10, 50, 9);
    t.Add(kEditBox, L"", kIdFolder, WS_TABSTOP | ES_AUTOHSCROLL, 62, 8, 146, 13, WS_EX_CLIENTEDGE);
    t.Add(kButton, L"&Browse...", kIdBrowse, WS_TABSTOP | BS_PUSHBUTTON, 212, 7, 40, 15);
    t.Add(kStatic, L"&Name:", kNoId, SS_LEFT, 8, 28, 50, 9);
    t.Add(kEditBox, L"", kIdName, WS_TABSTOP | ES_AUTOHSCROLL, 62, 26, 190, 13, WS_EX_CLIENTEDGE);
    t.Add(kStatic, L"&Start with:", kNoId, SS_LEFT, 8, 46, 50, 9);
    t.Add(kEditBox, L"", kIdCommands, WS_TABSTOP | ES_AUTOHSCROLL, 62, 44, 190, 13, WS_EX_CLIENTEDGE);
    t.Add(kStatic, L"DOS commands run on C:, such as KEEN1, or CD GAME; SETUP. Leave it empty for a DOS prompt.", kNoId,
          SS_LEFT, 62, 60, 190, 18);
    t.Add(kButton, L"&Close DOSBox when they end", kIdExit, WS_TABSTOP | BS_AUTOCHECKBOX, 62, 82, 190, 11);
    t.Add(kButton, L"Add", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 140, 106, 54, 15);
    t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 198, 106, 54, 15);
    if (DialogBoxIndirectParamW(plugin::Module(), t.get(), owner, GuardedDialogProc<Box::Proc>, reinterpret_cast<LPARAM>(&box)) != IDOK) return false;
    game = box.game;
    return true;
}

void AddGame() {
    Game g;
    if (!AddGameDialog(plugin::MainWindow(), g)) return;
    Json games = plugin::Setting("dosbox")["games"];
    if (!games.isArray()) games = Json::MakeArray();
    Json j = Json::MakeObject(), commands = Json::MakeArray();
    j.set("name", g.name);
    j.set("folder", g.folder);
    for (const std::string& c : g.commands) commands.push(c);
    j.set("commands", commands);
    if (g.exitAfter) j.set("exitAfter", true);
    games.push(j);
    SaveKey("games", games);
    ReadSettings(false);
    plugin::Host()->ContributionsChanged(plugin::Host()->host, "dosbox");
}

// --- The plugin

int Load(const TnHostApi* host, char*, size_t) {
    plugin::Host() = host;
    FindEmulators();
    ReadSettings(true);
    return 1;
}

void Unload() {
    // The host closes the sessions first; any left are closed here.
    for (Running* r : std::vector<Running*>(g_running.begin(), g_running.end())) {
        std::lock_guard<std::mutex> lock(r->mutex);
        r->closing = true;
    }
    for (Running* r : std::vector<Running*>(g_running.begin(), g_running.end())) {
        StopLooking(r);
        if (r->process) TerminateProcess(r->process, 1);
        SetEvent(r->stop);
        if (r->waiter.joinable()) r->waiter.join();
        for (HANDLE h : {r->process, r->job, r->stop})
            if (h) CloseHandle(h);
        delete r;
    }
    g_running.clear();
    plugin::Host() = nullptr;
}

void Sections(void* context, void (*add)(void*, const TnSection*)) {
    const TnSection s{kSection, kColor, "DOSBox, DOSBox-X and DOSBox Staging aren't installed"};
    add(context, &s);
}

void Profiles(void* context, void (*add)(void*, const TnProfile*)) {
    g_profileIds.clear();
    g_profileNames.clear();
    for (const Emulator& e : g_emulators) {
        g_profileIds.push_back("run:" + e.id);
        g_profileNames.push_back(e.name);
    }
    if (!g_emulators.empty())
        for (const Game& g : g_games) {
            g_profileIds.push_back("game:" + g.name);
            g_profileNames.push_back(g.name);
        }
    for (size_t i = 0; i < g_profileIds.size(); ++i) {
        const bool game = g_profileIds[i].rfind("game:", 0) == 0;
        TnProfile p{};
        p.id = g_profileIds[i].c_str();
        p.name = g_profileNames[i].c_str();
        p.section = kSection;
        p.kind = "dosbox";
        p.icon = "\xF0\x9F\x95\xB9";
        p.color = kColor;
        p.sessionName = g_profileNames[i].c_str();
        p.flags = TN_PROFILE_PLUGIN_SESSION | (game ? 0 : TN_PROFILE_CHOOSE_VARIANT | TN_PROFILE_VARIANT_IS_FOLDER);
        add(context, &p);
    }
}

void SectionMenu(const char* section, void* context, void (*add)(void*, const TnMenuItem*)) {
    if (!section || !add) return;  // null: nothing to do
    if (std::string(section) != kSection) return;
    const TnMenuItem item{"addGame", "Add a game...", nullptr};
    add(context, &item);
}

void MenuItemChosen(const char* id) {
    if (!id) return;  // null: nothing to do
    if (std::string(id) == "addGame") AddGame();
}

// Which folder becomes C:.
void Variants(const char*, void* context, void (*add)(void*, const TnMenuItem*)) {
    if (!add) return;  // null: nothing to do
    std::string here;
    plugin::Host()->GetActiveSession(plugin::Host()->host, &here, [](void* c, const TnActiveSession* s) {
        const std::string kind = s->kind ? s->kind : "", cmd = s->commandLine ? s->commandLine : "";
        *static_cast<std::string*>(c) = folders::WindowsFolder(s->workingDirectory ? s->workingDirectory : "",
                                                               kind == "wsl" ? folders::DistroOf(cmd) : "");
    });
    std::vector<std::string> shown;
    auto offer = [&](const std::string& folder, const char* badge) {
        if (!IsFolder(folder) || std::find(shown.begin(), shown.end(), folder) != shown.end()) return;
        shown.push_back(folder);
        const std::string label = folder + " as C:";
        const TnMenuItem item{folder.c_str(), label.c_str(), badge};
        add(context, &item);
    };
    offer(here, "current");
    for (const std::string& f : g_recent) offer(f, "recent");
    const TnMenuItem choose{kChoose, "Choose a folder...", nullptr};
    add(context, &choose);
}

int VariantChosen(const char*, char* variant, size_t size) {
    if (!variant) return 0;  // null: nothing to do
    std::string folder = variant;
    if (folder == kChoose) {
        std::wstring picked;
        if (!plugin::PickFolder(plugin::MainWindow(), L"The folder to mount as C:", picked)) return 0;
        folder = WideToUtf8(picked);
    }
    g_recent = folders::Remember(g_recent, folder);
    SaveRecent();
    plugin::CopyOut(folder, variant, size);
    return 1;
}

int OpenSession(const char* profileId, const char* variant, int, int, const TnSessionIo* io, TnSession* out,
                char* error, size_t errorSize) {
    if (!profileId || !io || !out) return 0;  // null: nothing to do
    const std::string id = profileId;
    if (id.rfind("run:", 0) == 0) {
        const Emulator* e = EmulatorFor(id.substr(4));
        if (!e) {
            plugin::CopyOut("That DOSBox is no longer installed.", error, errorSize);
            return 0;
        }
        return Start(*e, variant ? variant : "", "", {}, {}, false, io, out, error, errorSize);
    }
    for (const Game& g : g_games) {
        if (id != "game:" + g.name) continue;
        const Emulator* e = EmulatorFor(g.emulator);
        if (!e) {
            plugin::CopyOut(g.emulator.empty() ? "No DOSBox is installed." : "The DOSBox this game names isn't installed.",
                            error, errorSize);
            return 0;
        }
        return Start(*e, g.folder, g.conf, g.mounts, g.commands, g.exitAfter, io, out, error, errorSize);
    }
    plugin::CopyOut("That game is no longer saved.", error, errorSize);
    return 0;
}

void Commands(void* context, void (*add)(void*, const TnCommand*)) {
    const TnCommand addGame{"addGame", "Add a DOSBox Game...", nullptr};
    add(context, &addGame);
}

void RunCommand(const char* id) {
    if (!id) return;  // null: nothing to do
    if (std::string(id) == "addGame") AddGame();
}

void SettingsChanged() {
    FindEmulators();
    ReadSettings(true);
}

void GetSettingsTab(void* context, void (*provide)(void*, const TnSettingsTab*)) {
    if (!provide) return;
    std::vector<std::pair<std::string, std::string>> items;
    items.push_back({"Embed DOSBox in pane", g_embed ? "Yes" : "No (separate window)"});
    items.push_back({"Detected emulators", std::to_string(g_emulators.size())});
    for (const Emulator& e : g_emulators) items.push_back({"Emulator: " + e.name, WideToUtf8(e.exe)});
    items.push_back({"Saved games", std::to_string(g_games.size())});
    for (const Game& g : g_games) items.push_back({"Game: " + g.name, g.folder});
    const std::vector<std::pair<std::string, std::string>> actions = {
        {"addGame", "Add DOSBox Game..."},
        {"toggleEmbed", g_embed ? "Disable Pane Embed" : "Enable Pane Embed"},
        {"rescan", "Rescan Emulators"},
    };
    plugin::ProvideSettingsTab(
        context, provide, "DOSBox",
        "Run DOSBox, DOSBox-X, and DOSBox Staging sessions embedded in Termi-nous panes with saved game configs.",
        "Stored under \"dosbox\" in settings.json.", items, actions);
}

int RunSettingsAction(const char* actionId, void*) {
    if (!actionId) return 0;
    const std::string id(actionId);
    if (id == "addGame") { AddGame(); return 1; }
    if (id == "toggleEmbed") {
        g_embed = !g_embed;
        Json cur = plugin::Setting("dosbox");
        if (!cur.isObject()) cur = Json::MakeObject();
        cur.set("embed", g_embed);
        std::string err;
        if (!plugin::SaveSetting("dosbox", cur, &err))
            plugin::ErrorBanner("Could not save DOSBox settings: " + err, 5000, kHelpSettingsFile);
        return 1;
    }
    if (id == "rescan") {
        FindEmulators();
        ReadSettings(true);  // the ones named in settings, which FindEmulators doesn't know, come back first
        if (plugin::Host()) plugin::Host()->ContributionsChanged(plugin::Host()->host, "dosbox");
        return 1;
    }
    return 0;
}

const TnPlugin kPlugin = {
    TN_PLUGIN_API_VERSION,
    "dosbox",
    "DOSBox",
    "DOSBox, DOSBox-X and DOSBox Staging in a DOSBox tab, with a folder of your choice, or a saved game's, as C:. "
    "DOSBox's window is shown in its pane, and can be popped out and put back.",
    "1.0",
    Load,
    nullptr,
    Unload,
    Sections,
    Profiles,
    SectionMenu,
    MenuItemChosen,
    Variants,
    OpenSession,
    Commands,
    RunCommand,
    nullptr,
    nullptr,
    SettingsChanged,
    VariantChosen,
    nullptr,  // HandleAction
    nullptr,  // SearchFiles
    nullptr,  // ListSecrets
    nullptr,  // ReadSecret
    GetSettingsTab,
    RunSettingsAction,
};

}  // namespace

extern "C" TN_PLUGIN_EXPORT const TnPlugin* TnGetPlugin(void) { return &kPlugin; }
