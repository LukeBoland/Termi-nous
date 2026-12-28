#include "Plugins.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <sstream>

#include "ErrorLog.h"
#include "DialogKit.h"
#include "HostLookup.h"
#include "Json.h"
#include "SecretVault.h"
#include "Utf.h"
#include "GuardedProc.h"

namespace tn {

struct PluginManager::Module {
    HMODULE library = nullptr;
    const TnPlugin* plugin = nullptr;
};

namespace {

void CopyOut(const std::string& text, char* buffer, size_t size) {
    if (!buffer || size == 0) return;
    const size_t n = std::min(text.size(), size - 1);
    std::memcpy(buffer, text.data(), n);
    buffer[n] = '\0';
}

std::string Str(const char* s) { return s ? s : ""; }

constexpr const char* kOtherVersion = "It was made for another version of Termi-nous. Get the one that came with this version.";

constexpr const char* kUnreadable = "settings.json couldn't be read, or has an error in it: correct it first.";

// Reads one top-level key of settings.json, as JSON text.
std::string ReadSetting(const std::string& key) {
    const Json value = ReadSettingsValue(key);
    return value.isNull() ? std::string() : value.Dump(0);
}

PluginManager* Self(void* host) { return static_cast<PluginManager*>(host); }

// How many calls into each plugin are running now, all on the window's thread. One that shows a box runs messages, and the
// plugin can't be unloaded from under it.
std::map<std::string, int>& Running() {
    static std::map<std::string, int> running;
    return running;
}

// Every call into a plugin goes through here: an exception it lets out is logged, with the reason in `why`, instead of
// ending Termi-nous.
template <typename Call>
bool CallPlugin(const std::string& id, const char* doing, Call&& call, std::string* why = nullptr) {
    struct Count {
        int& calls;
        explicit Count(int& c) : calls(c) { ++calls; }
        ~Count() { --calls; }
    } count(Running()[id]);
    try {
        call();
        return true;
    } catch (...) {
        const std::string text = CurrentExceptionText();
        LogError("The " + id + " plugin had an unexpected error, " + doing, text);
        if (why) *why = "The " + id + " plugin had an unexpected error: " + text;
        return false;
    }
}

// Whether a message box or another modal window is open on this thread: one whose owner is disabled meanwhile.
bool ModalOpen() {
    bool found = false;
    EnumThreadWindows(GetCurrentThreadId(), [](HWND w, LPARAM out) -> BOOL {
        const HWND owner = GetWindow(w, GW_OWNER);
        if (owner && !IsWindowEnabled(owner) && IsWindowEnabled(w) && IsWindowVisible(w)) *reinterpret_cast<bool*>(out) = true;
        return TRUE;
    }, reinterpret_cast<LPARAM>(&found));
    return found;
}

// A plugin's session, as PaneSession expects one.
class PluginSession : public ISession {
public:
    PluginSession(const TnPlugin* plugin, const Profile& profile, std::function<void(const char*, size_t)> onData,
                  std::function<void(int)> onExit)
        : plugin_(plugin), profile_(profile), onData_(std::move(onData)), onExit_(std::move(onExit)) {
        Live().insert(this);
    }
    ~PluginSession() override {
        Terminate();
        Live().erase(this);
    }

    // The sessions there are, so that a context a plugin passes back can be checked before it is used.
    static std::set<PluginSession*>& Live() {
        static std::set<PluginSession*> live;
        return live;
    }
    // Once the session has ended its window, if still there, no longer covers the pane: what it said shows instead.
    void* EmbeddedWindow() const override { return open_ && alive_ ? embedded_ : nullptr; }
    void* PluginContext() const override { return const_cast<PluginSession*>(this); }  // what io_.context is
    void SetEmbeddedWindow(void* window) { embedded_ = window; }

    bool Start(int cols, int rows, std::string* errorOut) override {
        if (!plugin_ || !plugin_->OpenSession) {
            if (errorOut)
                *errorOut = plugin_ ? "The " + profile_.plugin + " plugin can't start sessions."
                                    : "The " + profile_.plugin + " plugin isn't loaded. Turn it on in Settings > Plugins.";
            return false;
        }
        io_.context = this;
        io_.Output = [](void* self, const char* data, size_t size) {
            static_cast<PluginSession*>(self)->onData_(data, size);
        };
        io_.Exited = [](void* self, int code) {
            auto* s = static_cast<PluginSession*>(self);
            s->alive_ = false;
            s->exitCode_ = code;
            s->onExit_(code);
        };
        char error[512] = {};
        int opened = 0;
        std::string why;
        alive_ = true;  // before the call: a session can end before OpenSession returns
        CallPlugin(profile_.plugin, "starting a session", [&] {
            opened = plugin_->OpenSession(profile_.pluginProfile.c_str(), profile_.variant.c_str(), cols, rows, &io_, &session_,
                                          error, sizeof(error));
        }, &why);
        if (!opened) {
            alive_ = false;
            if (errorOut) *errorOut = !why.empty() ? why : error[0] ? error : "The " + profile_.plugin + " plugin didn't say why.";
            return false;
        }
        open_ = true;
        return true;
    }
    void Write(const std::string& data) override {
        if (open_ && session_.Write)
            CallPlugin(profile_.plugin, "sending what was typed", [&] { session_.Write(session_.self, data.data(), data.size()); });
    }
    void Resize(int cols, int rows) override {
        if (open_ && session_.Resize)
            CallPlugin(profile_.plugin, "resizing a session", [&] { session_.Resize(session_.self, cols, rows); });
    }
    void Terminate() override {
        if (!open_) return;
        open_ = false;
        alive_ = false;
        if (session_.Close) CallPlugin(profile_.plugin, "closing a session", [&] { session_.Close(session_.self); });
    }
    bool IsAlive() const override { return alive_; }
    int ExitCode() const override { return exitCode_; }

private:
    const TnPlugin* plugin_;
    Profile profile_;
    std::function<void(const char*, size_t)> onData_;
    std::function<void(int)> onExit_;
    TnSessionIo io_{};
    TnSession session_{};
    bool open_ = false;
    void* embedded_ = nullptr;
    std::atomic<bool> alive_{false};
    std::atomic<int> exitCode_{0};
};

}  // namespace

TnHostApi PluginManager::MakeApi(PluginManager* self) {
    TnHostApi api{};
    api.apiVersion = TN_PLUGIN_API_VERSION;
    api.host = self;
    api.MainWindow = [](void* h) -> void* { return Self(h)->host_.MainWindow(); };
    api.ActiveMonitor = [](void* h) -> void* { return Self(h)->host_.ActiveMonitorForPlugins(); };
    api.Theme = [](void* h) -> const char* {
        static thread_local std::string theme;
        theme = Self(h)->host_.Theme();
        return theme.c_str();
    };
    api.ProgramPath = [](void*) -> const wchar_t* {
        static std::wstring path = [] {
            std::wstring p(32768, L'\0');
            p.resize(GetModuleFileNameW(nullptr, p.data(), static_cast<DWORD>(p.size())));
            return p;
        }();
        return path.c_str();
    };
    api.ShowBanner = [](void* h, const char* text, int ms) { Self(h)->host_.ShowBanner(Str(text), ms > 0 ? ms : 4000); };
    api.ShowErrorBanner = [](void* h, const char* text, int ms, const char* helpFile, const char* section) {
        Self(h)->host_.ShowErrorBannerFor(Str(text), ms > 0 ? ms : 4000, Str(helpFile), Str(section));
    };
    api.ShowHelp = [](void* h, const char* helpFile, const char* section) { Self(h)->host_.ShowHelp(Str(helpFile), Str(section)); };
    api.GetSetting = [](void*, const char* key, char* buffer, size_t size) -> size_t {
        const std::string json = ReadSetting(Str(key));
        if (json.empty()) return 0;
        CopyOut(json, buffer, size);
        return json.size() + 1;
    };
    api.SetSetting = [](void*, const char* key, const char* json, char* error, size_t errorSize) -> int {
        Json value;
        std::string parseError;
        if (!Json::Parse(Str(json), value, &parseError)) {
            CopyOut("Not JSON: " + parseError, error, errorSize);
            return 0;
        }
        std::string problem;
        if (!UpdateSettingsFile({{Str(key), value}}, &problem)) {
            CopyOut(problem, error, errorSize);
            return 0;
        }
        return 1;
    };
    api.GetHosts = [](void*, const char* pluginId, char* buffer, size_t size) -> size_t {
        const Json hosts = HostsFor(ReadSettingsRoot(), Str(pluginId));
        if (hosts.isNull()) return 0;
        const std::string json = hosts.Dump(0);
        CopyOut(json, buffer, size);
        return json.size() + 1;
    };
    api.SaveHosts = [](void* h, const char* pluginId, const char* json, char* error, size_t errorSize) -> int {
        Json hosts;
        std::string problem;
        SettingsChanges changes;
        const Json before = ReadSettingsRoot();
        if (!Json::Parse(Str(json), hosts, &problem)) problem = "Not JSON: " + problem;
        else if (!before.isObject()) problem = kUnreadable;
        else if (!HostsSaved(before, Str(pluginId), hosts, changes)) problem = "They aren't a list of a plugin's hosts.";
        else if (Self(h)->SaveHostChanges(before, changes, Str(pluginId), problem)) return 1;
        CopyOut(problem, error, errorSize);
        return 0;
    };
    api.AddHost = [](void* h, const char* pluginId, const char* json, char* name, size_t nameSize, char* error,
                     size_t errorSize) -> int {
        Json added;
        std::string problem, called;
        SettingsChanges changes;
        const Json before = ReadSettingsRoot();
        CopyOut("", name, nameSize);
        if (!Json::Parse(Str(json), added, &problem)) {
            CopyOut("Not JSON: " + problem, error, errorSize);
            return 0;
        }
        if (!before.isObject()) {
            CopyOut(kUnreadable, error, errorSize);
            return 0;
        }
        const HostAdded result = tn::AddHost(before, Str(pluginId), added, changes, called, problem);
        if (result == HostAdded::No || (result == HostAdded::Yes && !Self(h)->SaveHostChanges(before, changes, "", problem))) {
            CopyOut(problem, error, errorSize);
            return 0;
        }
        CopyOut(called, name, nameSize);
        if (result == HostAdded::Already) return TN_HOST_ALREADY;
        return Self(h)->LoadedModule(Str(pluginId)) ? TN_HOST_ADDED : TN_HOST_PLUGIN_OFF;
    };
    api.ContributionsChanged = [](void* h, const char*) { Self(h)->host_.PluginContributionsChanged(); };
    api.SetBarMark = [](void* h, const char* pluginId, const char* markId, const char* label, uint32_t color, int shown) {
        PluginManager& m = *Self(h);
        auto& marks = m.marks_;
        marks.erase(std::remove_if(marks.begin(), marks.end(),
                                   [&](const BarMark& b) { return b.pluginId == Str(pluginId) && b.id == Str(markId); }),
                    marks.end());
        if (shown) marks.push_back({Str(pluginId), Str(markId), Str(label), color});
        m.host_.PluginMarksChanged();
    };
    api.AddDialog = [](void* h, void* hwnd) { Self(h)->dialogs_.insert(static_cast<HWND>(hwnd)); };
    api.RemoveDialog = [](void* h, void* hwnd) { Self(h)->dialogs_.erase(static_cast<HWND>(hwnd)); };
    api.GetActiveSession = [](void* h, void* context, void (*got)(void*, const TnActiveSession*)) -> int {
        PluginHost::ActiveSession s;
        if (!got || !Self(h)->host_.ActiveSessionForPlugins(s)) return 0;
        TnActiveSession out{s.pluginId.c_str(),    s.profileId.c_str(),        s.profileName.c_str(), s.kind.c_str(),
                            s.commandLine.c_str(), s.workingDirectory.c_str(), s.title.c_str(),       s.sessionContext,
                            s.sessionId,           s.production ? 1 : 0,       s.timezone.c_str()};
        got(context, &out);
        return 1;
    };
    api.SetSidePanel = [](void* h, const char* pluginId, void* hwnd, int width) {
        Self(h)->SetSidePanel(Str(pluginId), static_cast<HWND>(hwnd), width);
    };
    api.OpenProfile = [](void* h, const char* pluginId, const char* profileId, const char* variant) {
        Self(h)->host_.OpenPluginProfile(Str(pluginId), Str(profileId), Str(variant));
    };
    api.OpenProfileElevated = [](void* h, const char* pluginId, const char* profileId) {
        Self(h)->host_.OpenPluginProfileElevated(Str(pluginId), Str(profileId));
    };
    api.TypeIntoActiveSession = [](void* h, const char* text, int pressEnter) -> int {
        return Self(h)->host_.TypeIntoActiveSession(Str(text), pressEnter != 0) ? 1 : 0;
    };
    api.OpenShellIn = [](void* h, const char* folder) { Self(h)->host_.OpenShellIn(Str(folder)); };
    api.EmbedWindow = [](void* h, void* context, void* window) -> int {
        auto* session = static_cast<PluginSession*>(context);
        if (!PluginSession::Live().count(session)) return 0;
        session->SetEmbeddedWindow(window && IsWindow(static_cast<HWND>(window)) ? window : nullptr);
        Self(h)->host_.EmbeddedWindowsChanged();
        return 1;
    };
    api.TypeSecretIntoActiveSession = [](void* h, const char* secret, int pressEnter, char* why, size_t whySize) -> int {
        std::string problem;
        // Straight from the plugin's buffer: no copy of the secret is kept here.
        if (Self(h)->host_.TypeSecretIntoActiveSession(secret ? secret : "", pressEnter != 0, problem)) return 1;
        CopyOut(problem, why, whySize);
        return 0;
    };
    api.GetSessionText = [](void* h, int what, void* context, void (*got)(void*, const char*, size_t, int)) -> int {
        std::string text;
        int which = 0;
        if (!got || !Self(h)->host_.SessionTextForPlugins(what, text, which)) return 0;
        got(context, text.c_str(), text.size(), which);
        return 1;
    };
    api.GetSessionState = [](void* h, uint64_t id, void* context, void (*got)(void*, const TnSessionState*)) -> int {
        PluginHost::SessionState s;
        if (!got || !Self(h)->host_.SessionStateForPlugins(id, s)) return 0;
        TnSessionState out{};
        out.sessionId = id;
        out.profileName = s.profileName.c_str();
        out.kind = s.kind.c_str();
        out.workingDirectory = s.workingDirectory.c_str();
        out.title = s.title.c_str();
        out.alive = s.alive ? 1 : 0;
        out.shellIntegration = s.shellIntegration ? 1 : 0;
        out.prompts = s.prompts;
        out.lastExitCode = s.lastExitCode;
        out.broadcast = s.broadcast ? 1 : 0;
        out.atPrompt = s.atPrompt;
        got(context, &out);
        return 1;
    };
    api.TypeIntoSession = [](void* h, uint64_t id, const char* text, int pressEnter) -> int {
        return Self(h)->host_.TypeIntoSession(id, Str(text), pressEnter != 0) ? 1 : 0;
    };
    api.SendKeyToSession = [](void* h, uint64_t id, uint32_t key, uint32_t mods, const char* text) -> int {
        return Self(h)->host_.SendKeyToSession(id, key, mods, Str(text)) ? 1 : 0;
    };
    api.GetSessionTextOf = [](void* h, uint64_t id, int what, void* context, void (*got)(void*, const char*, size_t, int)) -> int {
        std::string text;
        int which = 0;
        if (!got || !Self(h)->host_.SessionTextOfForPlugins(id, what, text, which)) return 0;
        got(context, text.c_str(), text.size(), which);
        return 1;
    };
    api.InvokePluginAction = [](void* h, const char* pluginId, const char* actionId, const char* payload, char* error,
                                size_t errorSize) -> int {
        std::string err;
        if (Self(h)->InvokePluginAction(Str(pluginId), Str(actionId), Str(payload), err)) return 1;
        CopyOut(err, error, errorSize);
        return 0;
    };
    api.ReadSavedPassword = [](void* h, const char* ref, const char* purpose, void* owner, void* context,
                               void (*got)(void*, const char*, size_t), char* error, size_t errorSize) -> int {
        std::string secret, why;
        if (!got || !Self(h)->ReadSavedPassword(Str(ref), Str(purpose), static_cast<HWND>(owner), secret, why)) {
            CopyOut(why, error, errorSize);
            return 0;
        }
        got(context, secret.c_str(), secret.size());
        WipeString(secret);
        return 1;
    };
    api.ChooseSavedPassword = [](void* h, void* owner, char* ref, size_t size) -> int {
        if (!ref || size == 0) return 0;
        std::string chosen = ref;
        if (!Self(h)->ChooseSavedPassword(static_cast<HWND>(owner), chosen)) return 0;
        if (chosen.size() >= size) return 0;
        CopyOut(chosen, ref, size);
        return 1;
    };
    return api;
}

// A plugin's new panel goes on top; one already there keeps its place when it changes size; one taken away lets the
// one under it show again.
void PluginManager::SetSidePanel(const std::string& pluginId, HWND hwnd, int width) {
    auto& panels = sidePanels_;
    const auto it = std::find_if(panels.begin(), panels.end(), [&](const SidePanel& p) { return p.pluginId == pluginId; });
    if (width > 0 && hwnd && it != panels.end()) *it = {pluginId, hwnd, width};
    else if (it != panels.end()) panels.erase(it);
    else if (width > 0 && hwnd) panels.push_back({pluginId, hwnd, width});
    for (size_t i = 0; i + 1 < panels.size(); ++i)
        if (IsWindow(panels[i].hwnd)) ShowWindow(panels[i].hwnd, SW_HIDE);
    host_.PluginMarksChanged();
}

PluginManager::PluginManager(PluginHost& host) : host_(host) { api_ = MakeApi(this); }

PluginManager::~PluginManager() { UnloadAll(); }

void PluginManager::LoadFolder(const std::filesystem::path& folder, const std::set<std::string>& disabled,
                               const LoadProgress& progress) {
    std::error_code ec;
    std::vector<std::filesystem::path> dlls;
    for (std::filesystem::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        std::wstring ext = it->path().extension().wstring();
        std::transform(ext.begin(), ext.end(), ext.begin(), ::towlower);
        if (it->is_regular_file(ec) && ext == L".dll") dlls.push_back(it->path());
    }
    std::sort(dlls.begin(), dlls.end());
    // Each file is read, then each one wanted is loaded: until they have been read, as if all were wanted.
    size_t step = 0, steps = dlls.size() * 2;
    for (const auto& path : dlls) {
        if (progress) progress(WideToUtf8(path.stem().wstring()), step++, steps);
        // Read what it is; keep it loaded only if it is wanted.
        DWORD oldMode = 0;
        SetThreadErrorMode(SEM_FAILCRITICALERRORS, &oldMode);  // the reason is given below, not in a box from Windows
        HMODULE library = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        const std::string loadError = library ? std::string() : WideToUtf8(LastErrorMessage());
        SetThreadErrorMode(oldMode, nullptr);
        if (!library) {
            Entry e;
            e.id = e.name = WideToUtf8(path.stem().wstring());
            e.path = path.wstring();
            e.problem = "Windows couldn't load " + WideToUtf8(path.filename().wstring()) + ": " + loadError;
            LogError("Loading the " + e.id + " plugin", e.problem);
            if (!Find(e.id)) entries_.push_back(e);
            continue;
        }
        auto get = reinterpret_cast<TnGetPluginFunction>(GetProcAddress(library, "TnGetPlugin"));
        const TnPlugin* plugin = get ? get() : nullptr;
        if (!plugin || !plugin->id || std::any_of(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.id == plugin->id; })) {
            FreeLibrary(library);
            continue;
        }
        Entry e;
        e.id = plugin->id;
        e.name = plugin->name ? plugin->name : plugin->id;
        e.description = Str(plugin->description);
        e.version = Str(plugin->version);
        e.path = path.wstring();
        e.hasSettings = plugin->ShowSettings != nullptr || plugin->GetSettingsTab != nullptr;
        if (plugin->apiVersion != TN_PLUGIN_API_VERSION) {
            e.problem = kOtherVersion;
            LogError("Loading the " + e.id + " plugin", e.problem);
        }
        FreeLibrary(library);
        entries_.push_back(e);
    }
    std::vector<Entry> wanted;
    for (const Entry& e : entries_)
        if (!disabled.count(e.id) && e.problem.empty()) wanted.push_back(e);
    steps = step + wanted.size();
    for (const Entry& e : wanted) {
        if (progress) progress(e.name, step++, steps);
        std::string error;
        Load(e.id, error);
    }
    if (progress) progress(std::string(), steps, steps);
}

const PluginManager::Entry* PluginManager::Find(const std::string& id) const {
    for (const Entry& e : entries_)
        if (e.id == id) return &e;
    return nullptr;
}

PluginManager::Module* PluginManager::LoadedModule(const std::string& id) const {
    auto it = modules_.find(id);
    return it == modules_.end() ? nullptr : it->second.get();
}

bool PluginManager::Load(const std::string& id, std::string& error) {
    auto entry = std::find_if(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.id == id; });
    if (entry == entries_.end()) {
        error = "There is no plugin called " + id + ".";
        return false;
    }
    if (entry->loaded) return true;
    HMODULE library = LoadLibraryExW(entry->path.c_str(), nullptr,
                                     LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    auto get = library ? reinterpret_cast<TnGetPluginFunction>(GetProcAddress(library, "TnGetPlugin")) : nullptr;
    const TnPlugin* plugin = get ? get() : nullptr;
    if (!plugin || plugin->apiVersion != TN_PLUGIN_API_VERSION) {
        error = entry->problem = plugin    ? kOtherVersion
                                 : library ? "It isn't a Termi-nous plugin."
                                           : "Windows couldn't load it: " + WideToUtf8(LastErrorMessage());
        if (library) FreeLibrary(library);
        LogError("Loading the " + id + " plugin", error);
        return false;
    }
    char problem[512] = {};
    int started = plugin->Load ? 0 : 1;
    std::string why;
    const bool answered = !plugin->Load || CallPlugin(id, "starting", [&] { started = plugin->Load(&api_, problem, sizeof(problem)); }, &why);
    if (!started) {
        Forget(id);
        // One that stopped halfway may have left a thread or a window running its code, so that code stays.
        if (answered) FreeLibrary(library);
        error = entry->problem = !answered ? why : problem[0] ? problem : "It couldn't start, and didn't say why.";
        if (answered) LogError("Loading the " + id + " plugin", error);
        return false;
    }
    auto module = std::make_unique<Module>();
    module->library = library;
    module->plugin = plugin;
    modules_[id] = std::move(module);
    entry->loaded = true;
    entry->problem.clear();
    host_.PluginContributionsChanged();
    return true;
}

bool PluginManager::CanUnload(const std::string& id, std::string& why) const {
    Module* m = LoadedModule(id);
    if (!m) return true;
    // A box of the plugin's own, or one it asked for, would return into code that is gone.
    if (Running()[id] || ModalOpen()) {
        why = "Close the box that is open in Termi-nous first.";
        return false;
    }
    if (!m->plugin->CanUnload) return true;
    char reason[512] = {};
    int can = 1;  // one that can't even say isn't kept for it
    CallPlugin(id, "saying whether it can stop", [&] { can = m->plugin->CanUnload(reason, sizeof(reason)); });
    if (can) return true;
    why = reason[0] ? reason : "It is busy.";
    return false;
}

bool PluginManager::Unload(const std::string& id, std::string& why) {
    Module* m = LoadedModule(id);
    if (!m) return true;
    if (!CanUnload(id, why)) return false;
    const bool stopped = !m->plugin->Unload || CallPlugin(id, "stopping", [&] { m->plugin->Unload(); });
    Forget(id);
    if (stopped) FreeLibrary(m->library);  // else something of it may still be running
    modules_.erase(id);
    for (Entry& e : entries_)
        if (e.id == id) e.loaded = false;
    host_.PluginContributionsChanged();
    host_.PluginMarksChanged();
    return true;
}

void PluginManager::UnloadAll() {
    for (auto& [id, m] : modules_) {
        if (!m->plugin->Unload || CallPlugin(id, "stopping", [&] { m->plugin->Unload(); })) FreeLibrary(m->library);
    }
    modules_.clear();
    marks_.clear();
    sidePanels_.clear();
    dialogs_.clear();
    for (Entry& e : entries_) e.loaded = false;
}

void PluginManager::Forget(const std::string& id) {
    marks_.erase(std::remove_if(marks_.begin(), marks_.end(), [&](const BarMark& b) { return b.pluginId == id; }),
                 marks_.end());
    sidePanels_.erase(std::remove_if(sidePanels_.begin(), sidePanels_.end(),
                                     [&](const SidePanel& p) { return p.pluginId == id; }),
                      sidePanels_.end());
}

std::vector<PluginManager::Section> PluginManager::Sections() const {
    std::vector<Section> out;
    for (const auto& [id, m] : modules_) {
        if (!m->plugin->Sections) continue;
        struct Ctx { std::vector<Section>* out; const std::string* id; } ctx{&out, &id};
        CallPlugin(id, "listing its tabs", [&] { m->plugin->Sections(&ctx, [](void* c, const TnSection* s) {
            auto* x = static_cast<Ctx*>(c);
            if (s && s->name) x->out->push_back({*x->id, s->name, Str(s->emptyHint), s->color});
        }); });
    }
    return out;
}

std::vector<Profile> PluginManager::Profiles() const {
    std::vector<Profile> out;
    for (const auto& [id, m] : modules_) {
        if (!m->plugin->Profiles) continue;
        struct Ctx { std::vector<Profile>* out; const std::string* id; } ctx{&out, &id};
        CallPlugin(id, "listing its profiles", [&] { m->plugin->Profiles(&ctx, [](void* c, const TnProfile* t) {
            auto* x = static_cast<Ctx*>(c);
            if (!t || !t->id || !t->name) return;
            Profile p;
            p.name = t->name;
            p.guid = "plugin:" + *x->id + ":" + t->id;
            p.plugin = *x->id;
            p.pluginProfile = t->id;
            p.section = Str(t->section);
            p.kind = t->kind ? t->kind : "local";
            p.icon = Str(t->icon);
            p.tabColor = t->color;
            p.hasTabColor = true;
            p.colorScheme = "Campbell";
            p.commandLine = Str(t->commandLine);
            p.sessionName = Str(t->sessionName);
            p.chooseVariant = (t->flags & TN_PROFILE_CHOOSE_VARIANT) != 0;
            p.variantIsFolder = (t->flags & TN_PROFILE_VARIANT_IS_FOLDER) != 0;
            p.production = (t->flags & TN_PROFILE_PRODUCTION) != 0;
            p.startingDirectory = Str(t->startingDirectory);
            p.timezone = Str(t->timezone);
            p.iconFile = Str(t->iconFile);
            if (t->flags & TN_PROFILE_PLUGIN_SESSION) p.type = ProfileType::Plugin;
            p.elevatable = static_cast<ElevatedShell>(t->elevated);
            p.dynamic = true;
            x->out->push_back(std::move(p));
        }); });
    }
    return out;
}

std::vector<PluginManager::MenuItem> PluginManager::SectionMenu(const std::string& section) const {
    std::vector<MenuItem> out;
    for (const auto& [id, m] : modules_) {
        if (!m->plugin->SectionMenu) continue;
        struct Ctx { std::vector<MenuItem>* out; const std::string* id; } ctx{&out, &id};
        CallPlugin(id, "listing its menu", [&] { m->plugin->SectionMenu(section.c_str(), &ctx, [](void* c, const TnMenuItem* i) {
            auto* x = static_cast<Ctx*>(c);
            if (i && i->id && i->label) x->out->push_back({*x->id, i->id, i->label, Str(i->badge)});
        }); });
    }
    return out;
}

bool PluginManager::VariantChosen(const std::string& pluginId, const std::string& profileId, std::string& variant) {
    Module* m = LoadedModule(pluginId);
    if (!m || !m->plugin->VariantChosen) return true;
    std::vector<char> buffer(32768, '\0');
    CopyOut(variant, buffer.data(), buffer.size());
    int start = 0;
    std::string why;
    if (!CallPlugin(pluginId, "choosing what to start with", [&] {
            start = m->plugin->VariantChosen(profileId.c_str(), buffer.data(), buffer.size());
        }, &why))
        host_.ShowErrorBannerFor(why, 6000, "termi-nous", HelpAt{"Plugins"}.section);
    if (!start) return false;
    buffer.back() = '\0';
    variant = buffer.data();
    return true;
}

std::vector<PluginManager::MenuItem> PluginManager::Variants(const std::string& pluginId,
                                                             const std::string& profileId) const {
    std::vector<MenuItem> out;
    Module* m = LoadedModule(pluginId);
    if (!m || !m->plugin->Variants) return out;
    struct Ctx { std::vector<MenuItem>* out; const std::string* id; } ctx{&out, &pluginId};
    CallPlugin(pluginId, "listing what to start with", [&] { m->plugin->Variants(profileId.c_str(), &ctx, [](void* c, const TnMenuItem* i) {
        auto* x = static_cast<Ctx*>(c);
        if (i && i->id && i->label) x->out->push_back({*x->id, i->id, i->label, Str(i->badge)});
    }); });
    return out;
}

std::vector<PluginManager::Command> PluginManager::Commands() const {
    std::vector<Command> out;
    for (const auto& [id, m] : modules_) {
        if (!m->plugin->Commands) continue;
        struct Ctx { std::vector<Command>* out; const std::string* id; } ctx{&out, &id};
        CallPlugin(id, "listing its commands", [&] { m->plugin->Commands(&ctx, [](void* c, const TnCommand* k) {
            auto* x = static_cast<Ctx*>(c);
            if (k && k->id && k->label) x->out->push_back({*x->id, k->id, k->label, Str(k->shortcut)});
        }); });
    }
    return out;
}

void PluginManager::MenuItemChosen(const std::string& pluginId, const std::string& itemId) {
    std::string why;
    if (Module* m = LoadedModule(pluginId); m && m->plugin->MenuItemChosen &&
        !CallPlugin(pluginId, "doing what was chosen in its menu", [&] { m->plugin->MenuItemChosen(itemId.c_str()); }, &why))
        host_.ShowErrorBannerFor(why, 6000, "termi-nous", HelpAt{"Plugins"}.section);
}

bool PluginManager::RunCommand(const std::string& action) {
    const size_t dot = action.find('.');
    if (dot == std::string::npos) return false;
    Module* m = LoadedModule(action.substr(0, dot));
    if (!m || !m->plugin->RunCommand) return false;
    std::string why;
    if (!CallPlugin(action.substr(0, dot), "running a command", [&] { m->plugin->RunCommand(action.substr(dot + 1).c_str()); }, &why))
        host_.ShowErrorBannerFor(why, 6000, "termi-nous", HelpAt{"Plugins"}.section);
    return true;
}

bool PluginManager::InvokePluginAction(const std::string& pluginId, const std::string& actionId,
                                       const std::string& payload, std::string& error) {
    Module* m = LoadedModule(pluginId);
    if (!m) {
        error = "The " + pluginId + " plugin isn't loaded.";
        return false;
    }
    if (!m->plugin->HandleAction) {
        error = "The " + pluginId + " plugin doesn't support that action.";
        return false;
    }
    char errBuf[512] = {};
    int handled = 0;
    if (!CallPlugin(pluginId, "handling an action", [&] {
            handled = m->plugin->HandleAction(actionId.c_str(), payload.c_str(), errBuf, sizeof(errBuf));
        }, &error))
        return false;
    if (handled) return true;
    error = errBuf[0] ? errBuf : ("The " + pluginId + " plugin couldn't handle " + actionId + ".");
    return false;
}

bool PluginManager::SearchFiles(const std::string& query, unsigned maxResults,
                                std::vector<std::pair<std::string, bool>>& matches, std::string& provider) {
    for (auto& [id, mod] : modules_) {
        Module* m = mod.get();
        if (!m || !m->plugin || !m->plugin->SearchFiles) continue;
        std::vector<std::pair<std::string, bool>> found;
        char name[128] = {};
        int answered = 0;
        CallPlugin(id, "searching for files", [&] { answered = m->plugin->SearchFiles(
            query.c_str(), maxResults, &found,
            [](void* c, const char* path, int isFolder) {
                if (path && *path) static_cast<std::vector<std::pair<std::string, bool>>*>(c)->push_back({path, isFolder != 0});
            },
            name, sizeof(name)); });
        if (!answered) continue;
        if (found.size() > maxResults) found.resize(maxResults);
        matches = std::move(found);
        provider = name[0] ? name : m->plugin->name;
        return true;
    }
    return false;
}

std::string PluginManager::SearchProvider() const {
    for (const auto& [id, mod] : modules_) {
        Module* m = mod.get();
        if (!m || !m->plugin || !m->plugin->SearchFiles) continue;
        char name[128] = {};
        int answered = 0;
        CallPlugin(id, "searching for files", [&] {
            answered = m->plugin->SearchFiles("", 0, nullptr, [](void*, const char*, int) {}, name, sizeof(name));
        });
        if (answered) {
            return name[0] ? std::string(name) : (m->plugin->name ? std::string(m->plugin->name) : id);
        }
    }
    return {};
}

void PluginManager::ShowSettings(const std::string& pluginId, HWND owner) {
    std::string why;
    if (Module* m = LoadedModule(pluginId); m && m->plugin->ShowSettings &&
        !CallPlugin(pluginId, "showing its settings", [&] { m->plugin->ShowSettings(owner); }, &why))
        host_.ShowErrorBannerFor(why, 6000, "termi-nous", HelpAt{"Plugins"}.section);
}

bool PluginManager::GetSettingsTab(const std::string& pluginId, SettingsTab& out) const {
    out = {};
    Module* m = LoadedModule(pluginId);
    if (!m || !m->plugin) return false;
    const Entry* entry = Find(pluginId);
    out.pluginId = pluginId;
    out.title = entry ? entry->name : (m->plugin->name ? m->plugin->name : pluginId);
    out.subtitle = entry ? entry->description : Str(m->plugin->description);

    bool provided = false;
    if (m->plugin->GetSettingsTab) {
        struct Ctx {
            SettingsTab* out;
            bool* provided;
        } ctx{&out, &provided};
        CallPlugin(pluginId, "describing its settings", [&] { m->plugin->GetSettingsTab(&ctx, [](void* c, const TnSettingsTab* t) {
            auto* x = static_cast<Ctx*>(c);
            if (!t) return;
            *x->provided = true;
            if (t->title && *t->title) x->out->title = t->title;
            if (t->subtitle) x->out->subtitle = t->subtitle;
            if (t->details) x->out->details = t->details;
            x->out->items.clear();
            if (t->items) {
                for (size_t i = 0; i < t->itemCount; ++i) {
                    const char* lbl = t->items[i].label;
                    const char* val = t->items[i].value;
                    if (lbl && *lbl) x->out->items.push_back({lbl, val ? val : ""});
                }
            }
            x->out->actions.clear();
            if (t->actions) {
                for (size_t i = 0; i < t->actionCount; ++i) {
                    const char* id = t->actions[i].id;
                    const char* lbl = t->actions[i].label;
                    if (id && *id && lbl && *lbl) x->out->actions.push_back({id, lbl});
                }
            }
        }); });
    }
    if (!provided) {
        if (entry && !entry->version.empty()) out.items.push_back({"Version", entry->version});
        out.items.push_back({"Status", "Loaded"});
        if (m->plugin->ShowSettings) out.actions.push_back({"_openSettings", "Open Settings..."});
    }
    return true;
}

std::vector<PluginManager::SettingsTab> PluginManager::SettingsTabs() const {
    std::vector<SettingsTab> tabs;
    for (const auto& [id, m] : modules_) {
        SettingsTab tab;
        if (GetSettingsTab(id, tab)) tabs.push_back(std::move(tab));
    }
    std::sort(tabs.begin(), tabs.end(), [](const SettingsTab& a, const SettingsTab& b) {
        return _stricmp(a.title.c_str(), b.title.c_str()) < 0;
    });
    return tabs;
}

bool PluginManager::RunSettingsAction(const std::string& pluginId, const std::string& actionId, HWND owner) {
    Module* m = LoadedModule(pluginId);
    if (!m || !m->plugin || actionId.empty()) return false;
    if (actionId == "_openSettings" && m->plugin->ShowSettings) {
        ShowSettings(pluginId, owner);
        return true;
    }
    int refresh = 0;
    std::string why;
    if (m->plugin->RunSettingsAction &&
        !CallPlugin(pluginId, "changing its settings", [&] { refresh = m->plugin->RunSettingsAction(actionId.c_str(), owner); }, &why))
        host_.ShowErrorBannerFor(why, 6000, "termi-nous", HelpAt{"Plugins"}.section);
    return refresh != 0;
}

void PluginManager::BarMarkClicked(const std::string& pluginId, const std::string& markId) {
    std::string why;
    if (Module* m = LoadedModule(pluginId); m && m->plugin->BarMarkClicked &&
        !CallPlugin(pluginId, "opening what its mark stands for", [&] { m->plugin->BarMarkClicked(markId.c_str()); }, &why))
        host_.ShowErrorBannerFor(why, 6000, "termi-nous", HelpAt{"Plugins"}.section);
}

std::vector<std::pair<std::string, std::string>> PluginManager::ListSecrets() const {
    std::vector<std::pair<std::string, std::string>> all;
    for (const auto& [id, m] : modules_) {
        if (!m || !m->plugin || !m->plugin->ListSecrets) continue;
        CallPlugin(id, "listing passwords", [&] { m->plugin->ListSecrets(&all, [](void* c, const char* ref, const char* label) {
            CredentialRef parsed;
            // Only references a host can be given.
            if (ref && ParseCredentialRef(ref, parsed))
                static_cast<std::vector<std::pair<std::string, std::string>>*>(c)->push_back({ref, label && *label ? label : ref});
        }); });
    }
    return all;
}

bool PluginManager::ReadSavedPassword(const std::string& ref, const std::string& purpose, HWND owner,
                                      std::string& secret, std::string& why) const {
    CredentialRef parsed;
    if (!ParseCredentialRef(ref, parsed)) {
        why = ValidateCredentialRef(ref.empty() ? "?" : ref);
        return false;
    }
    if (parsed.kind != CredentialRef::Manager) {
        if (ReadCredentialRef(ref, secret)) return true;
        why = "There is no saved password " + ref + " in Windows Credential Manager.";
        return false;
    }
    if (!owner) owner = host_.MainWindow();
    for (const auto& [id, m] : modules_) {
        if (!m || !m->plugin || !m->plugin->ReadSecret) continue;
        char problem[512] = {};
        int answer = 0;
        std::string failure;
        CallPlugin(id, "reading a password", [&] { answer = m->plugin->ReadSecret(
            ref.c_str(), purpose.c_str(), owner, &secret,
            [](void* c, const char* s, size_t n) {
                if (s) static_cast<std::string*>(c)->assign(s, n);
            },
            problem, sizeof(problem)); }, &failure);
        if (answer < 0) continue;
        if (answer > 0 && !secret.empty()) return true;
        WipeString(secret);
        why = !failure.empty() ? failure : problem[0] ? problem : "The password " + ref + " couldn't be read.";
        return false;
    }
    why = "The password " + ref + " is a password manager's: the Password Managers plugin, which reads it, isn't loaded.";
    return false;
}

std::vector<std::pair<std::string, std::string>> PluginManager::ListSaveTargets() const {
    std::vector<std::pair<std::string, std::string>> targets = {
        {"vault", "Termi-nous Secret Vault (Windows Credential Manager)"},
        {"cred", "Windows Credential Manager (Generic)"},
    };
    for (const auto& [id, m] : modules_) {
        if (!m || !m->plugin || !m->plugin->ListSaveTargets) continue;
        CallPlugin(id, "listing where passwords can be saved", [&] { m->plugin->ListSaveTargets(&targets, [](void* c, const char* tid, const char* label) {
            if (tid && *tid && label && *label)
                static_cast<std::vector<std::pair<std::string, std::string>>*>(c)->push_back({tid, label});
        }); });
    }
    return targets;
}

bool PluginManager::SaveSecretToTarget(const std::string& targetId, const std::string& title, const std::string& username,
                                       const std::string& secret, HWND owner, std::string& refOut,
                                       std::string& why) const {
    refOut.clear();
    why.clear();
    if (targetId == "vault") {
        if (!SetVaultSecret(title, secret, &why)) return false;
        refOut = "vault:" + title;
        return true;
    }
    if (targetId == "cred") {
        if (!SetGenericCredential(title, username, secret, &why)) return false;
        refOut = "cred:" + title;
        return true;
    }
    if (!owner) owner = host_.MainWindow();
    for (const auto& [id, m] : modules_) {
        if (!m || !m->plugin || !m->plugin->SaveSecret) continue;
        char refBuf[1024] = {};
        char errBuf[512] = {};
        int answer = 0;
        std::string failure;
        CallPlugin(id, "saving a password", [&] {
            answer = m->plugin->SaveSecret(targetId.c_str(), title.c_str(), username.c_str(), secret.c_str(), owner, refBuf,
                                           sizeof(refBuf), errBuf, sizeof(errBuf));
        }, &failure);
        if (answer < 0) continue;
        if (answer > 0 && refBuf[0]) {
            refOut = refBuf;
            return true;
        }
        why = !failure.empty() ? failure : errBuf[0] ? errBuf : "Couldn't save the credential into that password manager.";
        return false;
    }
    why = "That credential manager isn't available.";
    return false;
}

namespace {

enum : WORD {
    kIdPickList = 100, kIdPickManagers, kIdPickSaveNew, kIdPickNote,
    kIdSaveTarget = 200, kIdSaveTitle, kIdSaveUser, kIdSaveSecret, kIdSaveShow,
};

struct SaveSecretBox {
    const PluginManager* plugins = nullptr;
    std::vector<std::pair<std::string, std::string>> targets;
    std::string savedRef;
    std::string savedLabel;

    void UpdateUserField(HWND hwnd) const {
        const LRESULT sel = SendDlgItemMessageW(hwnd, kIdSaveTarget, CB_GETCURSEL, 0, 0);
        const bool isVault = sel >= 0 && static_cast<size_t>(sel) < targets.size() &&
                             targets[static_cast<size_t>(sel)].first == "vault";
        EnableWindow(GetDlgItem(hwnd, kIdSaveUser), !isVault);
    }

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            auto* self = reinterpret_cast<SaveSecretBox*>(lParam);
            for (const auto& t : self->targets)
                SendDlgItemMessageW(hwnd, kIdSaveTarget, CB_ADDSTRING, 0,
                                    reinterpret_cast<LPARAM>(Utf8ToWide(t.second).c_str()));
            if (!self->targets.empty()) SendDlgItemMessageW(hwnd, kIdSaveTarget, CB_SETCURSEL, 0, 0);
            self->UpdateUserField(hwnd);
            CenterOnOwner(hwnd);
            SetFocus(GetDlgItem(hwnd, kIdSaveTitle));
            return FALSE;
        }
        auto* self = reinterpret_cast<SaveSecretBox*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self || msg != WM_COMMAND) return FALSE;
        const WORD id = LOWORD(wParam);
        if (id == kIdSaveTarget && HIWORD(wParam) == CBN_SELCHANGE) {
            self->UpdateUserField(hwnd);
            return TRUE;
        }
        if (id == kIdSaveShow) {
            const bool show = IsDlgButtonChecked(hwnd, kIdSaveShow) == BST_CHECKED;
            HWND edit = GetDlgItem(hwnd, kIdSaveSecret);
            SendMessageW(edit, EM_SETPASSWORDCHAR, show ? 0 : static_cast<WPARAM>(L'\u25CF'), 0);
            InvalidateRect(edit, nullptr, TRUE);
            return TRUE;
        }
        if (id == IDOK) {
            const LRESULT sel = SendDlgItemMessageW(hwnd, kIdSaveTarget, CB_GETCURSEL, 0, 0);
            if (sel < 0 || static_cast<size_t>(sel) >= self->targets.size()) return TRUE;
            const auto& target = self->targets[static_cast<size_t>(sel)];
            const std::string title = GetText(hwnd, kIdSaveTitle);
            const std::string user = GetText(hwnd, kIdSaveUser);
            std::string secret = GetText(hwnd, kIdSaveSecret);
            std::string refOut, why;
            const bool ok = self->plugins->SaveSecretToTarget(target.first, title, user, secret, hwnd, refOut, why);
            WipeString(secret);
            if (!ok) {
                ErrorBox(hwnd, Utf8ToWide(why.empty() ? "Couldn't save credential." : why),
                         HelpAt{"Secret Vault and saved passwords", "termi-nous"});
                return TRUE;
            }
            SetDlgItemTextW(hwnd, kIdSaveSecret, L"");
            self->savedRef = refOut;
            self->savedLabel = refOut + "   (" + target.second + ")";
            EndDialog(hwnd, IDOK);
            return TRUE;
        }
        if (id == IDCANCEL) {
            SetDlgItemTextW(hwnd, kIdSaveSecret, L"");
            EndDialog(hwnd, IDCANCEL);
            return TRUE;
        }
        return FALSE;
    }
};

// The box for choosing a saved password: references with labels, Look in password managers, and Save new...
struct SavedPasswordBox {
    std::vector<std::pair<std::string, std::string>> items;  // reference, label
    std::string chosen;
    const PluginManager* plugins = nullptr;
    bool managers = false;  // whether a plugin can list password managers' entries

    void Fill(HWND hwnd) {
        HWND list = GetDlgItem(hwnd, kIdPickList);
        SendMessageW(list, LB_RESETCONTENT, 0, 0);
        int select = 0;
        for (size_t i = 0; i < items.size(); ++i) {
            SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(Utf8ToWide(items[i].second).c_str()));
            if (items[i].first == chosen) select = static_cast<int>(i);
        }
        SendMessageW(list, LB_SETCURSEL, static_cast<WPARAM>(select), 0);
    }

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            auto* self = reinterpret_cast<SavedPasswordBox*>(lParam);
            self->Fill(hwnd);
            if (!self->managers) {
                EnableWindow(GetDlgItem(hwnd, kIdPickManagers), FALSE);
                SetDlgItemTextW(hwnd, kIdPickNote, L"The Password Managers plugin isn't loaded.");
            }
            CenterOnOwner(hwnd);
            SetFocus(GetDlgItem(hwnd, kIdPickList));
            return FALSE;
        }
        auto* self = reinterpret_cast<SavedPasswordBox*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self || msg != WM_COMMAND) return FALSE;
        const WORD id = LOWORD(wParam);
        if (id == kIdPickManagers) {
            SetDlgItemTextW(hwnd, kIdPickNote, L"Looking in the password managers...");
            HCURSOR old = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
            const auto found = self->plugins->ListSecrets();
            SetCursor(old);
            for (const auto& item : found)
                if (std::none_of(self->items.begin(), self->items.end(), [&](const auto& i) { return i.first == item.first; }))
                    self->items.push_back(item);
            self->Fill(hwnd);
            EnableWindow(GetDlgItem(hwnd, kIdPickManagers), FALSE);
            SetDlgItemTextW(hwnd, kIdPickNote,
                            found.empty() ? L"No password manager answered: is one unlocked (Ctrl+Shift+U)?"
                                          : (std::to_wstring(found.size()) + L" entries from the password managers.").c_str());
            SetFocus(GetDlgItem(hwnd, kIdPickList));
            return TRUE;
        }
        if (id == kIdPickSaveNew) {
            SaveSecretBox saveBox;
            saveBox.plugins = self->plugins;
            saveBox.targets = self->plugins->ListSaveTargets();
            TemplateBuilder st(L"Save Credential to Credential Manager",
                               WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 276, 126);
            st.Add(kStatic, L"Save &into:", kNoId, SS_LEFT, 10, 12, 54, 9);
            st.Add(kComboBox, L"", kIdSaveTarget, WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 68, 10, 198, 110);
            st.Add(kStatic, L"&Name / Title:", kNoId, SS_LEFT, 10, 31, 54, 9);
            st.Add(kEditBox, L"", kIdSaveTitle, WS_TABSTOP | ES_AUTOHSCROLL, 68, 29, 198, 13, WS_EX_CLIENTEDGE);
            st.Add(kStatic, L"&Username:", kNoId, SS_LEFT, 10, 50, 54, 9);
            st.Add(kEditBox, L"", kIdSaveUser, WS_TABSTOP | ES_AUTOHSCROLL, 68, 48, 198, 13, WS_EX_CLIENTEDGE);
            st.Add(kStatic, L"&Password:", kNoId, SS_LEFT, 10, 69, 54, 9);
            st.Add(kEditBox, L"", kIdSaveSecret, WS_TABSTOP | ES_AUTOHSCROLL | ES_PASSWORD, 68, 67, 160, 13,
                   WS_EX_CLIENTEDGE);
            st.Add(kButton, L"Sho&w", kIdSaveShow, WS_TABSTOP | BS_AUTOCHECKBOX, 232, 68, 36, 11);
            st.Add(kStatic, L"Saved directly into the selected credential manager; only the reference is kept in Termi-nous.",
                   kNoId, SS_LEFT, 10, 86, 256, 16);
            st.Add(kButton, L"Save", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 154, 104, 54, 15);
            st.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 212, 104, 54, 15);
            if (DialogBoxIndirectParamW(GetModuleHandleW(nullptr), st.get(), hwnd, GuardedDialogProc<SaveSecretBox::Proc>,
                                        reinterpret_cast<LPARAM>(&saveBox)) == IDOK &&
                !saveBox.savedRef.empty()) {
                auto it = std::find_if(self->items.begin(), self->items.end(),
                                       [&](const auto& i) { return i.first == saveBox.savedRef; });
                if (it == self->items.end())
                    self->items.push_back({saveBox.savedRef, saveBox.savedLabel});
                self->chosen = saveBox.savedRef;
                self->Fill(hwnd);
                SetDlgItemTextW(hwnd, kIdPickNote, Utf8ToWide("Saved " + saveBox.savedRef).c_str());
            }
            SetFocus(GetDlgItem(hwnd, kIdPickList));
            return TRUE;
        }
        if (id == IDOK || (id == kIdPickList && HIWORD(wParam) == LBN_DBLCLK)) {
            const LRESULT at = SendDlgItemMessageW(hwnd, kIdPickList, LB_GETCURSEL, 0, 0);
            if (at == LB_ERR || at >= static_cast<LRESULT>(self->items.size())) return TRUE;
            self->chosen = self->items[static_cast<size_t>(at)].first;
            EndDialog(hwnd, IDOK);
            return TRUE;
        }
        if (id == IDCANCEL) {
            EndDialog(hwnd, IDCANCEL);
            return TRUE;
        }
        return FALSE;
    }
};

}  // namespace

bool PluginManager::ChooseSavedPassword(HWND owner, std::string& ref) const {
    SavedPasswordBox box;
    box.plugins = this;
    box.chosen = ref;
    for (const std::string& r : ListCredentialRefs())
        box.items.push_back({r, r + (r.rfind("vault:", 0) == 0 ? "   (Secret Vault)" : "   (Credential Manager)")});
    const bool managers = std::any_of(modules_.begin(), modules_.end(),
                                      [](const auto& m) { return m.second && m.second->plugin->ListSecrets; });
    TemplateBuilder t(L"Choose a Saved Password", WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME, 0, 0, 296, 188);
    t.Add(kStatic, L"&Saved passwords: Secret Vault, Windows Credential Manager, and external password managers.",
          kNoId, SS_LEFT, 8, 6, 280, 18);
    t.Add(L"ListBox", L"", kIdPickList, WS_TABSTOP | WS_VSCROLL | WS_BORDER | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT, 8, 26,
          280, 108);
    t.Add(kButton, L"&Look in password managers", kIdPickManagers, WS_TABSTOP | BS_PUSHBUTTON, 8, 138, 108, 15);
    t.Add(kButton, L"&Save new...", kIdPickSaveNew, WS_TABSTOP | BS_PUSHBUTTON, 120, 138, 62, 15);
    t.Add(kStatic, L"", kIdPickNote, SS_LEFT | SS_NOPREFIX, 8, 156, 280, 10);
    t.Add(kButton, L"Use", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 176, 168, 54, 15);
    t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 234, 168, 54, 15);
    box.managers = managers;
    if (!owner) owner = host_.MainWindow();
    const INT_PTR answer = DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, GuardedDialogProc<SavedPasswordBox::Proc>,
                                                   reinterpret_cast<LPARAM>(&box));
    if (answer != IDOK || box.chosen.empty()) return false;
    ref = box.chosen;
    return true;
}

void PluginManager::SettingsChanged() {
    for (const auto& [id, m] : modules_)
        if (m->plugin->SettingsChanged) CallPlugin(id, "reading its settings again", [&] { m->plugin->SettingsChanged(); });
}

bool PluginManager::SaveHostChanges(const Json& before, const std::vector<std::pair<std::string, Json>>& changes,
                                    const std::string& except, std::string& error) {
    if (changes.empty()) return true;
    if (!UpdateSettingsFile(changes, &error)) return false;
    const Json after = ReadSettingsRoot();
    for (const std::string& id : HostPlugins()) {
        Module* m = id == except ? nullptr : LoadedModule(id);
        if (!m || !m->plugin->SettingsChanged || HostsFor(before, id).Dump(0) == HostsFor(after, id).Dump(0)) continue;
        CallPlugin(id, "reading its hosts again", [&] { m->plugin->SettingsChanged(); });
    }
    if (Module* m = except == kMapPlugin ? nullptr : LoadedModule(kMapPlugin);
        m && m->plugin->SettingsChanged && before[kHostLookupKey].Dump(0) != after[kHostLookupKey].Dump(0))
        CallPlugin(kMapPlugin, "reading the hosts again", [&] { m->plugin->SettingsChanged(); });
    host_.PluginContributionsChanged();
    return true;
}

bool PluginManager::SaveHostRecord(const HostRecord* before, const HostRecord* after, std::string& error) {
    const Json settings = ReadSettingsRoot();
    if (!settings.isObject()) {
        error = kUnreadable;
        return false;
    }
    SettingsChanges changes;
    return SaveHost(settings, before, after, changes, error) && SaveHostChanges(settings, changes, "", error);
}

std::unique_ptr<ISession> PluginManager::CreateSession(const Profile& profile,
                                                       std::function<void(const char*, size_t)> onData,
                                                       std::function<void(int)> onExit) {
    Module* m = LoadedModule(profile.plugin);
    return std::make_unique<PluginSession>(m ? m->plugin : nullptr, profile, std::move(onData), std::move(onExit));
}

}  // namespace tn
