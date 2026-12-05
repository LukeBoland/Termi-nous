// The AI Assistant plugin: a chat with Claude (Anthropic), Gemini (Google) or a local model (Ollama, LM Studio) in a
// panel beside the terminal, that can be shown the active session's output with secrets masked; commands suggested
// from a description, typed at the prompt for the user to run; commands run by the assistant itself in a session the
// user grants it, each one approved first and written to a log; and its settings, with the API key kept in Windows
// Credential Manager.
#include <algorithm>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "../PluginKit.h"
#include "AiCore.h"
#include "AiHttp.h"
#include "DialogKit.h"
#include "Utf.h"

#include <commctrl.h>
#include <shlobj.h>
#include <uxtheme.h>
#include <wincred.h>
#include <windowsx.h>

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "uxtheme.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")

namespace {

using namespace tn;
using namespace tn::ai;

constexpr wchar_t kClassName[] = L"TermiNousAssistantPanel";
constexpr float kMaxWidth = 560.0f;
constexpr UINT kMsgUpdate = WM_APP + 60;
constexpr size_t kMaxContext = 24000;  // characters of session output sent at most (the end of it)
// Less for a local model: Ollama's default context is a few thousand tokens, and what doesn't fit is cut from the front,
// system prompt and all.
constexpr size_t kMaxLocalContext = 8000;
// A command the assistant runs: how much of its output goes back (the end of it), how long it is waited for, and how
// many it may run for one message before it has to stop and say where things are.
constexpr size_t kMaxToolOutput = 12000, kMaxLocalToolOutput = 4000;
constexpr ULONGLONG kCommandTimeout = 120000;
constexpr int kMaxSteps = 25;
constexpr UINT_PTR kToolTimer = 61;
constexpr UINT_PTR kRetryTimer = 62;  // asking again later, when another window was modal

enum : int {
    kIdTranscript = 100, kIdInput, kIdSend, kIdStop, kIdNew, kIdType, kIdSettings, kIdClose, kIdContext, kIdStatus, kIdModel,
    kIdGrant,
};

// --- Settings and keys

struct Settings {
    Provider provider = Provider::Anthropic;
    std::string anthropicModel, geminiModel, localModel;
    std::string localServer;  // empty: Ollama's or LM Studio's, whichever answers
    std::string& model() { return ModelFor(provider); }
    std::string& ModelFor(Provider p) {
        return p == Provider::Anthropic ? anthropicModel : p == Provider::Gemini ? geminiModel : localModel;
    }
};

const char* ProviderId(Provider p) { return p == Provider::Gemini ? "gemini" : p == Provider::Local ? "local" : "anthropic"; }

Settings LoadSettings() {
    Settings s;
    const Json j = plugin::Setting("assistant");
    const std::string provider = j["provider"].asString();
    s.provider = provider == "gemini" ? Provider::Gemini : provider == "local" ? Provider::Local : Provider::Anthropic;
    s.anthropicModel = j["anthropicModel"].asString();
    s.geminiModel = j["geminiModel"].asString();
    s.localModel = j["localModel"].asString();
    s.localServer = j["localServer"].asString();
    return s;
}

bool SaveSettings(const Settings& s) {
    Json j = Json::MakeObject();
    j.set("provider", ProviderId(s.provider));
    if (!s.anthropicModel.empty()) j.set("anthropicModel", s.anthropicModel);
    if (!s.geminiModel.empty()) j.set("geminiModel", s.geminiModel);
    if (!s.localModel.empty()) j.set("localModel", s.localModel);
    if (!s.localServer.empty()) j.set("localServer", s.localServer);
    std::string error;
    if (plugin::SaveSetting("assistant", j, &error)) return true;
    plugin::Banner("The assistant's settings couldn't be saved: " + error, 6000);
    return false;
}

const char* ProviderName(Provider p) { return p == Provider::Anthropic ? "Claude" : p == Provider::Gemini ? "Gemini" : "Local model"; }

std::wstring KeyTarget(Provider p) {
    return p == Provider::Anthropic ? L"Termi-nous AI Anthropic" : p == Provider::Gemini ? L"Termi-nous AI Gemini" : L"Termi-nous AI Local";
}

std::string EnvValue(const wchar_t* name) {
    wchar_t buffer[512];
    const DWORD n = GetEnvironmentVariableW(name, buffer, 512);
    std::string v = n > 0 && n < 512 ? WideToUtf8(std::wstring(buffer, n)) : std::string();
    SecureZeroMemory(buffer, sizeof(buffer));
    return v;
}

// The API key: saved in Credential Manager, or else in the environment. `source` says where it came from.
bool GetKey(Provider p, std::string& key, std::string* source = nullptr) {
    PCREDENTIALW cred = nullptr;
    if (CredReadW(KeyTarget(p).c_str(), CRED_TYPE_GENERIC, 0, &cred)) {
        key.assign(reinterpret_cast<const char*>(cred->CredentialBlob), cred->CredentialBlobSize);
        SecureZeroMemory(cred->CredentialBlob, cred->CredentialBlobSize);
        CredFree(cred);
        if (source) *source = "saved in Windows Credential Manager";
        return !key.empty();
    }
    const wchar_t* names[2] = {L"ANTHROPIC_API_KEY", nullptr};
    if (p == Provider::Gemini) {
        names[0] = L"GEMINI_API_KEY";
        names[1] = L"GOOGLE_API_KEY";
    } else if (p == Provider::Local) {
        return false;  // a local server needs none, unless one is saved
    }
    for (const wchar_t* name : names) {
        if (!name) continue;
        key = EnvValue(name);
        if (!key.empty()) {
            if (source) *source = "from the " + WideToUtf8(name) + " environment variable";
            return true;
        }
    }
    return false;
}

bool SaveKey(Provider p, const std::string& key) {
    const std::wstring target = KeyTarget(p);
    CREDENTIALW cred{};
    cred.Type = CRED_TYPE_GENERIC;
    cred.TargetName = const_cast<wchar_t*>(target.c_str());
    cred.CredentialBlobSize = static_cast<DWORD>(key.size());
    cred.CredentialBlob = reinterpret_cast<LPBYTE>(const_cast<char*>(key.data()));
    cred.Persist = CRED_PERSIST_LOCAL_MACHINE;
    cred.UserName = const_cast<wchar_t*>(p == Provider::Anthropic ? L"Anthropic API key"
                                         : p == Provider::Gemini  ? L"Gemini API key"
                                                                  : L"Local model server key");
    return CredWriteW(&cred, 0) != FALSE;
}

// --- The panel's state

HWND g_panel, g_model, g_new, g_settingsButton, g_close, g_transcript, g_type, g_context, g_input, g_status, g_stop, g_send, g_grantBox;
HFONT g_font, g_mono;
HBRUSH g_background, g_field;
COLORREF g_bg, g_fieldBg, g_text, g_dim;
bool g_classRegistered = false;
int g_width = 0;

std::vector<Turn> g_turns;  // the conversation
std::string g_command;      // the last command suggested, for "Type it"

// The session the user lets the assistant run commands in (0: none), by the host's number for it, and its name.
uint64_t g_grant = 0;
std::string g_grantName;
bool g_noAsk = false;  // the user chose not to be asked again in this chat (risky commands still ask)
int g_steps = 0;       // commands run for the user's last message

// The calls of the last answer, worked through one at a time on the window's thread, and what they came to.
std::vector<ToolCall> g_calls;
size_t g_callAt = 0;
std::vector<ToolResult> g_results;
bool g_ranAny = false;      // a command was run in this round
bool g_callsStopped = false;
struct Running {
    bool active = false;
    uint64_t session = 0;
    std::string sessionName;
    std::string command;
    uint32_t promptsBefore = 0;
    bool integration = false;  // the shell marks its prompts: one more means the command has finished
    ULONGLONG started = 0, lastChange = 0;
    std::string lastScreen;
} g_running;

// The request under way, on a thread of its own.
struct Job {
    Request request;
    std::string key;
    Server server;            // where the request goes
    bool suggestion = false;  // a command from a description, not part of the conversation
    bool pickModel = false;   // Gemini or a local model with no model chosen: one from the list
    bool findServer = false;  // a local model with no server set: Ollama's or LM Studio's, whichever answers now
    HttpCall http;
    std::thread thread;
    // Shared with the thread, under `lock`.
    std::mutex lock;
    std::string pending;  // text not shown yet
    bool finished = false;
    Answer answer;
    std::string error;
    std::string chosenModel;
};
std::unique_ptr<Job> g_job;

COLORREF Rgb(unsigned v) { return RGB((v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF); }
float Scale() { return static_cast<float>(GetDpiForWindow(plugin::MainWindow() ? plugin::MainWindow() : GetDesktopWindow())) / 96.0f; }
int Px(float dip) { return static_cast<int>(dip * Scale() + 0.5f); }

std::wstring ForEdit(const std::string& text) {
    std::wstring w = Utf8ToWide(text), out;
    out.reserve(w.size());
    for (size_t i = 0; i < w.size(); ++i) {
        if (w[i] == L'\n' && (i == 0 || w[i - 1] != L'\r')) out += L'\r';
        out += w[i];
    }
    return out;
}

// The end of `text`, at most `most` bytes, starting on a whole UTF-8 character.
std::string Tail(const std::string& text, size_t most) {
    if (text.size() <= most) return text;
    size_t at = text.size() - most;
    while (at < text.size() && (static_cast<unsigned char>(text[at]) & 0xC0) == 0x80) ++at;
    return text.substr(at);
}

void Append(const std::string& text) {
    const int end = GetWindowTextLengthW(g_transcript);
    SendMessageW(g_transcript, EM_SETSEL, end, end);
    SendMessageW(g_transcript, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(ForEdit(text).c_str()));
    SendMessageW(g_transcript, EM_SCROLLCARET, 0, 0);
}

void SetStatus(const std::string& text) { SetWindowTextW(g_status, Utf8ToWide(text).c_str()); }

bool CallsUnderWay() { return g_running.active || g_callAt < g_calls.size(); }

void UpdateButtons() {
    const bool busy = g_job != nullptr || CallsUnderWay();
    EnableWindow(g_send, !busy);
    EnableWindow(g_stop, busy);
    EnableWindow(g_type, !busy && !g_command.empty());
    EnableWindow(g_new, !busy);
}

void ShowModel() {
    Settings s = LoadSettings();
    std::string model = s.model();
    if (model.empty())
        model = s.provider == Provider::Anthropic ? DefaultModel(Provider::Anthropic, {})
                : s.provider == Provider::Gemini  ? "Gemini Flash, latest"
                                                  : "the server's first model";
    SetWindowTextW(g_model, Utf8ToWide(std::string(ProviderName(s.provider)) + " - " + model).c_str());
}

// --- Theme and layout

void ApplyTheme() {
    const std::string theme = plugin::Host() ? plugin::Host()->Theme(plugin::Host()->host) : "dark";
    const bool contrast = theme == "highContrast", light = theme == "light";
    if (contrast) {
        g_bg = GetSysColor(COLOR_WINDOW);
        g_fieldBg = GetSysColor(COLOR_WINDOW);
        g_text = GetSysColor(COLOR_WINDOWTEXT);
        g_dim = GetSysColor(COLOR_GRAYTEXT);
    } else {
        g_bg = Rgb(light ? 0xF3F4F6 : 0x181B22);
        g_fieldBg = Rgb(light ? 0xFFFFFF : 0x11141A);
        g_text = Rgb(light ? 0x1F2937 : 0xD6DAE1);
        g_dim = Rgb(light ? 0x6B7280 : 0x8A93A3);
    }
    if (g_background) DeleteObject(g_background);
    if (g_field) DeleteObject(g_field);
    g_background = CreateSolidBrush(g_bg);
    g_field = CreateSolidBrush(g_fieldBg);
    const bool dark = !light && !contrast;
    for (HWND b : {g_new, g_settingsButton, g_close, g_type, g_stop, g_send, g_context, g_grantBox})
        SetWindowTheme(b, dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
    for (HWND e : {g_transcript, g_input}) SetWindowTheme(e, dark ? L"DarkMode_Explorer" : nullptr, nullptr);
    InvalidateRect(g_panel, nullptr, TRUE);
}

void MakeFonts() {
    if (g_font) DeleteObject(g_font);
    if (g_mono) DeleteObject(g_mono);
    NONCLIENTMETRICSW m{sizeof(m)};
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(m), &m, 0, static_cast<UINT>(96 * Scale()));
    g_font = CreateFontIndirectW(&m.lfMessageFont);
    LOGFONTW mono = m.lfMessageFont;
    wcscpy_s(mono.lfFaceName, L"Cascadia Mono");
    g_mono = CreateFontIndirectW(&mono);
    for (HWND h : {g_model, g_new, g_settingsButton, g_close, g_type, g_context, g_status, g_stop, g_send, g_input, g_grantBox})
        if (h) SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
    SendMessageW(g_transcript, WM_SETFONT, reinterpret_cast<WPARAM>(g_mono), TRUE);
}

void Layout() {
    if (!g_panel) return;
    RECT rc{};
    GetClientRect(g_panel, &rc);
    const int pad = Px(8), row = Px(26), gap = Px(6), w = rc.right - rc.left;
    const int button = Px(64), closeWidth = Px(28);
    int y = pad;
    MoveWindow(g_close, w - pad - closeWidth, y, closeWidth, row, TRUE);
    MoveWindow(g_settingsButton, w - pad - closeWidth - gap - button, y, button, row, TRUE);
    MoveWindow(g_new, w - pad - closeWidth - 2 * gap - 2 * button, y, button, row, TRUE);
    MoveWindow(g_model, pad + Px(2), y + Px(5), std::max(10, w - 2 * pad - closeWidth - 3 * gap - 2 * button), row - Px(5), TRUE);
    y += row + gap;
    const int inputHeight = Px(72);
    const int bottom = rc.bottom - pad;
    const int statusTop = bottom - row;
    const int inputTop = statusTop - gap - inputHeight;
    const int optionsTop = inputTop - gap - row;
    const int grantTop = optionsTop - gap - row;
    MoveWindow(g_transcript, pad, y, w - 2 * pad, std::max(10, grantTop - gap - y), TRUE);
    MoveWindow(g_grantBox, pad, grantTop, w - 2 * pad, row, TRUE);
    MoveWindow(g_type, pad, optionsTop, Px(110), row, TRUE);
    MoveWindow(g_context, pad + Px(118), optionsTop, std::max(10, w - 2 * pad - Px(118)), row, TRUE);
    MoveWindow(g_input, pad, inputTop, w - 2 * pad, inputHeight, TRUE);
    MoveWindow(g_send, w - pad - button, statusTop, button, row, TRUE);
    MoveWindow(g_stop, w - pad - 2 * button - gap, statusTop, button, row, TRUE);
    MoveWindow(g_status, pad + Px(2), statusTop + Px(5), std::max(10, w - 2 * pad - 2 * button - 2 * gap), row - Px(5), TRUE);
}

void Place(bool show) {
    int width = 0;
    if (show) {
        RECT rc{};
        GetClientRect(plugin::MainWindow(), &rc);
        width = static_cast<int>(std::min(kMaxWidth, static_cast<float>(rc.right - rc.left) / Scale() * 0.42f));
    }
    if (width == g_width) return;
    g_width = width;
    plugin::Host()->SetSidePanel(plugin::Host()->host, "assistant", width ? g_panel : nullptr, width);
    if (!width) ShowWindow(g_panel, SW_HIDE);
}

void ClosePanel() {
    Place(false);
    if (plugin::MainWindow()) SetFocus(plugin::MainWindow());
}

// --- Talking to the provider

struct SessionInfo {
    bool any = false;
    std::string kind, profile, folder;
    uint64_t id = 0;
};

SessionInfo ActiveSession() {
    SessionInfo info;
    plugin::Host()->GetActiveSession(plugin::Host()->host, &info, [](void* c, const TnActiveSession* s) {
        auto* i = static_cast<SessionInfo*>(c);
        i->any = true;
        i->kind = s->kind ? s->kind : "";
        i->profile = s->profileName ? s->profileName : "";
        i->folder = s->workingDirectory ? s->workingDirectory : "";
        i->id = s->sessionId;
    });
    return info;
}

// --- Sessions the assistant may run commands in

struct StateOf {
    bool found = false, alive = false, integration = false, broadcast = false;
    std::string profile, kind, folder;
    uint32_t prompts = 0;
    int exitCode = -1;
    int atPrompt = -1;  // 1 at an empty prompt, 0 not, -1 can't tell
};

StateOf SessionStateOf(uint64_t id) {
    StateOf st;
    if (!id || !plugin::Host()->GetSessionState) return st;
    plugin::Host()->GetSessionState(plugin::Host()->host, id, &st, [](void* c, const TnSessionState* s) {
        auto* o = static_cast<StateOf*>(c);
        o->found = true;
        o->alive = s->alive != 0;
        o->integration = s->shellIntegration != 0;
        o->broadcast = s->broadcast != 0;
        o->profile = s->profileName ? s->profileName : "";
        o->kind = s->kind ? s->kind : "";
        o->folder = s->workingDirectory ? s->workingDirectory : "";
        o->prompts = s->prompts;
        o->exitCode = s->lastExitCode;
        o->atPrompt = s->atPrompt;
    });
    return st;
}

std::string TextOf(uint64_t id, int what, int* which = nullptr) {
    struct Got {
        std::string text;
        int which = 0;
    } got;
    if (!plugin::Host()->GetSessionTextOf ||
        !plugin::Host()->GetSessionTextOf(plugin::Host()->host, id, what, &got, [](void* c, const char* t, size_t n, int w) {
            auto* g = static_cast<Got*>(c);
            g->text.assign(t, n);
            g->which = w;
        }))
        return {};
    if (which) *which = got.which;
    return got.text;
}

void ShowGrant() {
    if (!g_grantBox) return;
    const std::string text = g_grant ? "Let it &run commands in " + g_grantName + " (you approve each one)"
                                     : std::string("Let it &run commands in this session (you approve each one)");
    SetWindowTextW(g_grantBox, Utf8ToWide(text).c_str());
    Button_SetCheck(g_grantBox, g_grant ? BST_CHECKED : BST_UNCHECKED);
}

// Lets the assistant run commands in the active session, or stops it.
void Grant(bool on) {
    g_noAsk = false;  // "don't ask again" was for the session it was given in
    if (!on) {
        if (g_grant && g_transcript) Append("[The assistant can no longer run commands in " + g_grantName + ".]\n\n");
        g_grant = 0;
        g_grantName.clear();
        ShowGrant();
        return;
    }
    const SessionInfo s = ActiveSession();
    if (!s.any || !s.id) {
        plugin::Banner("There is no session to let the assistant use.", 4000);
        ShowGrant();
        return;
    }
    g_grant = s.id;
    g_grantName = s.profile.empty() ? s.kind : s.profile;
    if (g_grantName.empty()) g_grantName = "this session";
    ShowGrant();
    if (g_transcript)
        Append("[The assistant can now run commands in " + g_grantName +
               ", in that session alone: you see and approve each one before it runs. Untick the box to stop it.]\n\n");
}

// The record of what the assistant ran: %APPDATA%\Termi-nous\assistant.log, a line for each command, never its output.
void LogAction(const std::string& session, const std::string& outcome, const std::string& command, int exitCode = -1) {
    PWSTR folder = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &folder))) return;
    std::wstring path = std::wstring(folder) + L"\\Termi-nous";
    CoTaskMemFree(folder);
    CreateDirectoryW(path.c_str(), nullptr);
    path += L"\\assistant.log";
    SYSTEMTIME t;
    GetLocalTime(&t);
    char when[32];
    snprintf(when, sizeof(when), "%04u-%02u-%02u %02u:%02u:%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    // The command with secrets masked, and nothing that would break the line or its columns.
    std::string shown = RedactSecrets(command);
    for (char& c : shown)
        if (static_cast<unsigned char>(c) < 0x20) c = ' ';
    std::string line = std::string(when) + "\t" + session + "\t" + outcome + "\t" +
                       (exitCode >= 0 ? std::to_string(exitCode) : std::string("-")) + "\t" + shown + "\r\n";
    HANDLE f = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD wrote = 0;
    WriteFile(f, line.data(), static_cast<DWORD>(line.size()), &wrote, nullptr);
    CloseHandle(f);
}

Tool RunCommandTool() {
    Tool t;
    t.name = "run_command";
    t.description =
        "Runs one command line in the terminal session the user granted, once they approve it, and returns its output "
        "(the end of it, secrets masked) and its exit code where the shell reports one. One line, for that session's "
        "shell; nothing interactive, nothing that waits for input or runs forever (it is waited for 2 minutes).";
    Json str = Json::MakeObject();
    str.set("type", "string");
    Json command = str, why = str;
    command.set("description", "The command, a single line, for the session's shell.");
    why.set("description", "One short sentence for the user: why you want to run it.");
    Json props = Json::MakeObject();
    props.set("command", std::move(command));
    props.set("why", std::move(why));
    Json required = Json::MakeArray();
    required.push("command");
    required.push("why");
    t.schema = Json::MakeObject();
    t.schema.set("type", "object");
    t.schema.set("properties", std::move(props));
    t.schema.set("required", std::move(required));
    return t;
}

// The tool goes with every request while a session is granted, and with any whose conversation has used it (a
// provider won't take tool calls in the history of a request without tools).
bool OfferTools() {
    if (g_grant) return true;
    for (const Turn& t : g_turns)
        if (!t.calls.empty() || !t.results.empty()) return true;
    return false;
}

std::string SessionLine(const SessionInfo& s) {
    if (!s.any) return "There is no terminal session open.";
    std::string line = "The user's active terminal session is " + (s.profile.empty() ? s.kind : s.profile);
    if (!s.kind.empty() && s.kind != s.profile) line += " (" + s.kind + ")";
    if (!s.folder.empty()) line += ", in " + s.folder;
    return line + ".";
}

// The active session's text, secrets masked: the selection; else the last command as typed and its output (where the
// shell marks its commands); else the screen.
bool SessionOutput(std::string& text, int& masked, std::string& what) {
    struct Got {
        std::string text;
        int which = 0;
    } got;
    const auto read = [&](int kind) {
        got = Got();
        return plugin::Host()->GetSessionText(plugin::Host()->host, kind, &got, [](void* c, const char* t, size_t n, int which) {
                   auto* g = static_cast<Got*>(c);
                   g->text.assign(t, n);
                   g->which = which;
               }) != 0 &&
               !got.text.empty();
    };
    if (read(TN_TEXT_SELECTION)) what = "the selection";
    else if (read(TN_TEXT_LAST_COMMAND) && got.which == TN_TEXT_LAST_COMMAND) what = "the last command and its output";
    else if (read(TN_TEXT_SCREEN)) what = "the screen";
    else return false;
    // Masked first, so a secret's start isn't cut off and the rest sent.
    const size_t most = LoadSettings().provider == Provider::Local ? kMaxLocalContext : kMaxContext;
    text = Tail(RedactSecrets(got.text, &masked), most);
    return true;
}

std::string ChatSystem() {
    std::string s =
        "You are the assistant built into Termi-nous, a terminal for Windows with tabs for PowerShell, Command Prompt, "
        "WSL, SSH, serial, telnet and more. Help with terminal work: commands, errors, scripts and tools. Be brief and "
        "practical. Put a command the user could run in a fenced code block, one command per block, written for "
        "their shell. Terminal output has secrets masked as [REDACTED]; never ask for them. ";
    const StateOf granted = SessionStateOf(g_grant);
    if (g_grant && granted.found) {
        std::string where = g_grantName;
        if (!granted.kind.empty() && granted.kind != g_grantName) where += " (" + granted.kind + ")";
        if (!granted.folder.empty()) where += ", in " + granted.folder;
        s += "The user has let you run commands in one session, " + where +
             ", with the run_command tool: they see and approve each command before it runs, and you get its output "
             "back. Use it to look things up and to check your work, one single-line command at a time, written for "
             "that shell. Prefer commands that only read; before changing or deleting anything, say what and why. "
             "Never start editors, pagers, interactive programs or anything that waits for input or runs on. If the "
             "user declines a command, don't run it again: ask, or suggest another way. Other sessions you can't use. ";
    } else {
        s += "You can't run anything yourself: the user runs what you suggest (they can let you run commands in a "
             "session from the assistant's panel). ";
    }
    return s + SessionLine(ActiveSession());
}

// A provider's list of models, from `server`.
// A provider's list of models, from `server`, through `call` (so that Stop can end it).
bool FetchModels(HttpCall& call, const Server& server, Provider p, const std::string& key, std::string& body, int& status,
                 std::string& error) {
    call.SetDirect(p == Provider::Local);
    return call.Run(server.host, server.port, server.secure, "GET", ModelsPath(p, server.base), ModelsHeaders(p, key), "",
                    [&](const char* d, size_t n) {
                        if (body.size() < (4u << 20)) body.append(d, n);
                        return true;
                    },
                    status, error);
}

// Why no local server could be used: none of Ollama's and LM Studio's answered, or the one set didn't.
std::string NoLocalServer(bool searched, const Server& server, const std::string& error) {
    if (searched)
        return "Neither Ollama (127.0.0.1:11434) nor LM Studio (127.0.0.1:1234) answered. Start one of them (in LM Studio, "
               "turn on its server under Developer), or enter the server's address in Settings.";
    return "Nothing answered at " + ServerText(server) + ": is the local model's server running? (" + error + ")";
}

void RunJob(Job* job) {
    Answer& answer = job->answer;
    const Provider provider = job->request.provider;
    const auto fail = [&](const std::string& why) {
        std::lock_guard<std::mutex> hold(job->lock);
        job->error = why;
        job->finished = true;
        SecureZeroMemory(job->key.data(), job->key.size());
        PostMessageW(g_panel, kMsgUpdate, 0, 0);
    };
    // Gemini with no model chosen: Google's current Flash the key can use. A local model: the server, if none is set
    // (Ollama's, then LM Studio's), and its first model, if none is chosen.
    if (job->pickModel || job->findServer) {
        std::vector<Server> servers{job->server};
        if (job->findServer) {
            servers.clear();
            for (const std::string& text : LocalServers()) {
                Server s;
                if (ParseServer(text, s)) servers.push_back(s);
            }
        }
        std::string body, error;
        int status = 0;
        bool found = false;
        for (const Server& s : servers) {
            body.clear();
            error.clear();
            status = 0;
            if (job->http.stopped()) break;
            if (FetchModels(job->http, s, provider, job->key, body, status, error) && status == 200) {
                job->server = s;
                found = true;
                break;
            }
            if (status != 0) break;  // a server answered, with an error: that one is the one
        }
        if (job->http.stopped()) return fail("Stopped.");
        if (!found) {
            if (status != 0) return fail(ErrorText(provider, status, body));
            if (provider == Provider::Local && job->http.unreachable()) return fail(NoLocalServer(job->findServer, job->server, error));
            if (provider == Provider::Local) return fail(error);
            return fail(error.empty() ? "No Gemini model could be found for this key." : error);
        }
        if (job->pickModel) {
            job->request.model = DefaultModel(provider, ParseModels(provider, body));
            if (job->request.model.empty())
                return fail(provider == Provider::Local
                                ? "The local server at " + ServerText(job->server) +
                                      " has no models yet. With Ollama, `ollama pull` and a model's name (such as "
                                      "llama3.2) fetches one; in LM Studio, download one and load it."
                                : std::string("No Gemini model could be found for this key."));
            job->chosenModel = job->request.model;
        }
    }
    job->request.base = job->server.base;
    SseParser parser;
    StreamReader reader(provider);
    std::string errorBody, error;
    int status = 0;
    const std::string headers = RequestHeaders(job->request, job->key);
    job->http.SetDirect(provider == Provider::Local);
    const bool sent = job->http.Run(job->server.host, job->server.port, job->server.secure, "POST", RequestPath(job->request), headers,
                                    RequestBody(job->request),
                                    [&](const char* d, size_t n) {
                                        if (status != 200) {
                                            if (errorBody.size() < 65536) errorBody.append(d, n);
                                            return true;
                                        }
                                        std::vector<SseParser::Event> events;
                                        parser.Feed(d, n, events);
                                        std::string delta;
                                        for (const auto& e : events) reader.Event(e, &delta);
                                        if (!delta.empty()) {
                                            std::lock_guard<std::mutex> hold(job->lock);
                                            job->pending += delta;
                                            PostMessageW(g_panel, kMsgUpdate, 0, 0);
                                        }
                                        return true;
                                    },
                                    status, error);
    SecureZeroMemory(job->key.data(), job->key.size());
    {
        std::string held;  // text the reader kept back until the end
        reader.Finish(&held);
        if (!held.empty() && status == 200) {
            std::lock_guard<std::mutex> hold(job->lock);
            job->pending += held;
        }
    }
    std::lock_guard<std::mutex> hold(job->lock);
    job->answer = reader.answer();
    if (!sent && provider == Provider::Local && job->http.unreachable()) job->error = NoLocalServer(false, job->server, error);
    else if (!sent) job->error = error;
    else if (status != 200) job->error = ErrorText(provider, status, errorBody);
    else if (!answer.error.empty()) job->error = answer.error;
    job->finished = true;
    PostMessageW(g_panel, kMsgUpdate, 0, 0);
}

bool StartJob(Request request, bool suggestion) {
    if (g_job) return false;
    auto job = std::make_unique<Job>();
    const bool local = request.provider == Provider::Local;
    if (!GetKey(request.provider, job->key) && !local) {
        Append(std::string("[No API key for ") + ProviderName(request.provider) +
               " yet. Choose Settings to enter one; it is kept in Windows Credential Manager.]\n\n");
        return false;
    }
    if (local) {
        const Settings s = LoadSettings();
        std::string why;
        if (!s.localServer.empty() && !ParseServer(s.localServer, job->server, &why)) {
            Append("[The local server's address in Settings can't be used: " + why + "]\n\n");
            return false;
        }
        job->findServer = s.localServer.empty();
        if (job->findServer) job->server = ServerFor(Provider::Local, "");
    } else {
        job->server = ServerFor(request.provider, "");
    }
    job->pickModel = request.provider != Provider::Anthropic && request.model.empty();
    job->request = std::move(request);
    job->suggestion = suggestion;
    Job* raw = job.get();
    g_job = std::move(job);
    raw->thread = std::thread([raw] { RunJob(raw); });
    UpdateButtons();
    return true;
}

Request NewRequest() {
    Settings s = LoadSettings();
    Request r;
    r.provider = s.provider;
    r.model = s.model();
    if (r.model.empty() && r.provider == Provider::Anthropic) r.model = DefaultModel(Provider::Anthropic, {});
    return r;
}

// Sends what is in the input box (or `text`), with the session's output if asked for.
Provider g_turnsProvider = Provider::Anthropic;  // whose answers are in the conversation

void Send(const std::string& given = std::string(), bool withOutput = false) {
    if (g_job || CallsUnderWay()) return;
    std::string text = given;
    if (text.empty()) {
        const int n = GetWindowTextLengthW(g_input);
        std::wstring w(static_cast<size_t>(n) + 1, L'\0');
        GetWindowTextW(g_input, w.data(), n + 1);
        w.resize(static_cast<size_t>(n));
        text = WideToUtf8(w);
    }
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' ')) text.pop_back();
    if (text.empty()) return;
    std::string message = text, note;
    if (withOutput || Button_GetCheck(g_context) == BST_CHECKED) {
        std::string output, what;
        int masked = 0;
        if (SessionOutput(output, masked, what) && !output.empty()) {
            message = "Here is " + what + " from my terminal:\n```\n" + output + "\n```\n\n" + text;
            note = "Sent " + what + " (" + std::to_string(output.size()) + " characters" +
                   (masked ? ", " + std::to_string(masked) + (masked == 1 ? " secret" : " secrets") + " masked" : std::string()) + ").";
        }
    }
    Request r = NewRequest();
    // Another provider can't read the last one's answers (their content and tool calls): the chat starts over.
    if (!g_turns.empty() && r.provider != g_turnsProvider) {
        g_turns.clear();
        Append("[Another provider: the chat starts over from here.]\n\n");
    }
    g_turnsProvider = r.provider;
    r.system = ChatSystem();
    r.effort = "medium";
    r.turns = g_turns;
    if (OfferTools()) r.tools.push_back(RunCommandTool());
    // After calls that weren't followed by an answer (stopped), what the user says goes with what they came to.
    const bool merge = !g_turns.empty() && g_turns.back().user && !g_turns.back().results.empty();
    if (merge) r.turns.back().text = message;
    else r.turns.push_back({true, message, Json()});
    Append("You: " + text + "\n\n" + ProviderName(r.provider) + ": ");
    if (!StartJob(r, false)) return;
    if (merge) g_turns.back().text = message;
    else g_turns.push_back({true, message, Json()});
    g_steps = 0;
    SetWindowTextW(g_input, L"");
    // Some models think a while before the first word: the status says it is coming.
    SetStatus(note.empty() ? "Waiting for the answer..." : note + " Waiting for the answer...");
}

// A command from a description, typed by "Type it".
void Suggest(const std::string& description, bool withOutput) {
    if (g_job || CallsUnderWay()) return;
    std::string message = description, note;
    if (withOutput) {
        std::string output, what;
        int masked = 0;
        if (SessionOutput(output, masked, what) && !output.empty()) {
            message = "Here is " + what + " from my terminal:\n```\n" + output + "\n```\n\n" + description;
            if (masked) note = std::to_string(masked) + (masked == 1 ? " secret" : " secrets") + " masked. ";
        }
    }
    Request r = NewRequest();
    r.system = "You turn a description into one command for the user's shell, which the user will read and run "
               "themselves. " + SessionLine(ActiveSession()) +
               " Answer with the command (a single line, for that shell) and a one or two sentence explanation. If "
               "it would delete, overwrite or change things, say so in the explanation. If it can't be done in one "
               "line, give the closest useful command and say what is missing.";
    r.effort = "low";
    r.maxTokens = 4000;
    Json schema = Json::MakeObject();
    schema.set("type", "object");
    Json props = Json::MakeObject();
    Json str = Json::MakeObject();
    str.set("type", "string");
    props.set("command", str);
    props.set("explanation", str);
    schema.set("properties", std::move(props));
    Json required = Json::MakeArray();
    required.push("command");
    required.push("explanation");
    schema.set("required", std::move(required));
    schema.set("additionalProperties", false);
    r.schema = std::move(schema);
    r.turns.push_back({true, message, Json()});
    Append("Command for: " + description + "\n");
    if (!StartJob(r, true)) return;
    SetStatus(note + "Working out the command...");
}

// --- Commands the assistant runs

// Asks the user whether to run `command`. A risky one always asks, with "Don't run" as the default.
bool Approve(const std::string& command, const std::string& why, const std::string& risk, const std::string& warning) {
    if (g_noAsk && risk.empty()) {
        Append("[Run without asking, as you chose for this chat.]\n");
        return true;
    }
    std::wstring content = L"In " + Utf8ToWide(g_grantName) + L":\n\n" + Utf8ToWide(command);
    if (!why.empty()) content += L"\n\nWhy: " + Utf8ToWide(why);
    if (!risk.empty()) content += L"\n\nCareful: " + Utf8ToWide(risk);
    if (!warning.empty()) content += L"\n\n" + Utf8ToWide(warning);
    // The task dialog, from comctl32 version 6 where the process has it; else a message box.
    // It can come up while the user is typing elsewhere: "Don't run it" is the default, "Run it" has no access key,
    // and it can't be chosen for the first moment, so that keys meant for something else can't run the command.
    using TaskDialogFn = HRESULT(WINAPI*)(const TASKDIALOGCONFIG*, int*, int*, BOOL*);
    HMODULE comctl = GetModuleHandleW(L"comctl32.dll");
    auto taskDialog = comctl ? reinterpret_cast<TaskDialogFn>(GetProcAddress(comctl, "TaskDialogIndirect")) : nullptr;
    enum { kRun = 100, kSkip };
    if (taskDialog) {
        const TASKDIALOG_BUTTON buttons[] = {{kRun, L"Run it"}, {kSkip, L"&Don't run it"}};
        TASKDIALOGCONFIG c{};
        c.cbSize = sizeof(c);
        c.hwndParent = plugin::MainWindow();
        c.dwFlags = TDF_POSITION_RELATIVE_TO_WINDOW | TDF_ALLOW_DIALOG_CANCELLATION | TDF_CALLBACK_TIMER;
        c.pfCallback = [](HWND dialog, UINT note, WPARAM wParam, LPARAM, LONG_PTR) -> HRESULT {
            if (note == TDN_CREATED) SendMessageW(dialog, TDM_ENABLE_BUTTON, kRun, FALSE);
            else if (note == TDN_TIMER && wParam >= 800) SendMessageW(dialog, TDM_ENABLE_BUTTON, kRun, TRUE);
            return S_OK;
        };
        c.pszWindowTitle = L"AI Assistant";
        c.pszMainIcon = risk.empty() ? TD_INFORMATION_ICON : TD_WARNING_ICON;
        c.pszMainInstruction = L"The assistant wants to run a command";
        c.pszContent = content.c_str();
        c.cButtons = 2;
        c.pButtons = buttons;
        c.nDefaultButton = kSkip;
        if (risk.empty()) c.pszVerificationText = L"Don't ask again in this chat (risky commands still ask)";
        int chosen = 0;
        BOOL dontAsk = FALSE;
        if (SUCCEEDED(taskDialog(&c, &chosen, nullptr, &dontAsk))) {
            if (chosen == kRun && dontAsk) g_noAsk = true;
            return chosen == kRun;
        }
    }
    const std::wstring question = L"The assistant wants to run a command.\n\n" + content + L"\n\nRun it?";
    return MessageBoxW(plugin::MainWindow(), question.c_str(), L"AI Assistant",
                       (risk.empty() ? MB_ICONQUESTION : MB_ICONWARNING) | MB_DEFBUTTON2 | MB_YESNO) == IDYES;
}

void ContinueAfterCalls();

// Whether `command` would type exactly what it shows: no control characters (ESC, DEL, C1) and none of the invisible
// ones that change how text is shown (bidirectional marks, zero-width spaces).
bool PlainCommand(const std::string& command) {
    for (size_t i = 0; i < command.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(command[i]);
        if ((c < 0x20 && c != '\t') || c == 0x7F) return false;
        const unsigned char n1 = i + 1 < command.size() ? static_cast<unsigned char>(command[i + 1]) : 0;
        const unsigned char n2 = i + 2 < command.size() ? static_cast<unsigned char>(command[i + 2]) : 0;
        if (c == 0xC2 && n1 >= 0x80 && n1 <= 0x9F) return false;                                        // U+0080-009F
        if (c == 0xE2 && n1 == 0x80 && ((n2 >= 0x8B && n2 <= 0x8F) || (n2 >= 0xAA && n2 <= 0xAE))) return false;  // U+200B-200F, U+202A-202E
        if (c == 0xE2 && n1 == 0x81 && n2 >= 0xA6 && n2 <= 0xA9) return false;                          // U+2066-2069
        if (c == 0xEF && n1 == 0xBB && n2 == 0xBF) return false;                                        // U+FEFF
    }
    return true;
}

void Answered(ToolResult result) {
    g_results.push_back(std::move(result));
    ++g_callAt;
}

// Works through the calls left: refuses what can't be run, asks about the rest, and starts the next one; when all have
// been answered, sends what they came to back to the model.
void NextCall() {
    while (g_callAt < g_calls.size()) {
        const ToolCall& call = g_calls[g_callAt];
        ToolResult result;
        result.id = call.id;
        result.name = call.name;
        result.error = true;
        std::string command = call.input["command"].asString();
        const std::string why = call.input["why"].asString();
        while (!command.empty() && (command.back() == ' ' || command.back() == '\t')) command.pop_back();
        while (!command.empty() && (command.front() == ' ' || command.front() == '\t')) command.erase(0, 1);
        StateOf st = SessionStateOf(g_grant);
        if (call.name != "run_command") {
            result.content = "There is no tool called " + call.name + ".";
        } else if (g_callsStopped) {
            result.content = "Not run: the user stopped.";
        } else if (!g_grant) {
            result.content = "The user hasn't let you run commands (or has stopped letting you). Suggest the command instead.";
        } else if (!st.found || !st.alive) {
            result.content = "The session the user granted has closed.";
            Grant(false);
        } else if (g_steps >= kMaxSteps) {
            result.content = "That is " + std::to_string(kMaxSteps) +
                             " commands for this message. Stop here and tell the user where things stand; they can ask you to carry on.";
        } else if (command.empty()) {
            result.content = "No command was given.";
        } else if (command.find_first_of("\r\n") != std::string::npos) {
            result.content = "Give one line at a time: run the commands one after another.";
        } else if (!PlainCommand(command)) {
            result.content = "The command has control or invisible characters; write it in plain text.";
        } else if (st.atPrompt == 0) {
            result.content = "The session isn't at an empty prompt: a command is still running there, or something is typed "
                             "at it. Ask the user to finish it, then try again.";
        } else if (!IsWindowEnabled(plugin::MainWindow())) {
            // Another window is modal (a dialog, a menu): asked once it has gone.
            SetTimer(g_panel, kRetryTimer, 500, nullptr);
            return;
        } else {
            Append("[Wants to run in " + g_grantName + "]  " + command + "\n" + (why.empty() ? "" : "  Why: " + why + "\n"));
            const std::string warning = st.atPrompt < 0 ? "This shell doesn't mark its prompt: check that nothing is running "
                                                          "or typed at it before running this."
                                                        : std::string();
            const bool approved = Approve(command, why, RiskyCommand(command), warning);
            // As it is now, after the question: the session may have closed, moved on or been taken back meanwhile.
            st = SessionStateOf(g_grant);
            const std::string name = g_grantName;
            if (!approved) {
                Append("[Not run: you declined it.]\n\n");
                LogAction(name, "declined", command);
                result.content = "The user declined to run it.";
            } else if (!g_grant || !st.found || !st.alive || st.atPrompt == 0 || g_callsStopped) {
                Append("[Not run: the session closed, was taken back, or became busy meanwhile.]\n\n");
                LogAction(name, "failed", command);
                result.content = "Not run: the session closed, the user stopped letting you use it, or it became busy.";
            } else if (!plugin::Host()->TypeIntoSession(plugin::Host()->host, g_grant, command.c_str(), 1)) {
                Append("[It couldn't be typed into " + name + ".]\n\n");
                LogAction(name, "failed", command);
                result.content = "It couldn't be typed into the session.";
            } else {
                LogAction(name, g_noAsk ? "ran (not asked)" : "ran", command);
                ++g_steps;
                g_ranAny = true;
                g_running = Running();
                g_running.active = true;
                g_running.session = g_grant;
                g_running.sessionName = name;
                g_running.command = command;
                g_running.promptsBefore = st.prompts;
                g_running.integration = st.integration;
                g_running.started = g_running.lastChange = GetTickCount64();
                SetTimer(g_panel, kToolTimer, 250, nullptr);
                SetStatus("Running in " + g_grantName + "... (Stop ends the wait)");
                UpdateButtons();
                return;
            }
        }
        Answered(std::move(result));
    }
    ContinueAfterCalls();
}

void BeginCalls(const std::vector<ToolCall>& calls) {
    g_calls = calls;
    g_callAt = 0;
    g_results.clear();
    g_ranAny = false;
    g_callsStopped = false;
    UpdateButtons();
    NextCall();
}

// The command under way has finished (or the wait has ended): its output, the end of it with secrets masked, goes back.
void FinishRun(const StateOf& st, const std::string& note) {
    KillTimer(g_panel, kToolTimer);
    const Running run = g_running;
    g_running = Running();
    std::string output;
    int which = 0;
    if (st.found && run.integration) {
        // The last command's text, if it is this one (it isn't when the command cleared the screen and its mark went).
        output = TextOf(run.session, TN_TEXT_LAST_COMMAND, &which);
        const std::string firstLine = output.substr(0, output.find('\n'));
        if (which != TN_TEXT_LAST_COMMAND || firstLine.find(run.command) == std::string::npos) output.clear();
    }
    if (output.empty() && st.found) output = TextOf(run.session, TN_TEXT_SCREEN);
    // Masked first, so a secret's start isn't cut off and the rest sent; then the end of it.
    int masked = 0;
    output = RedactSecrets(output, &masked);
    const size_t most = LoadSettings().provider == Provider::Local ? kMaxLocalToolOutput : kMaxToolOutput;
    const bool cut = output.size() > most;
    output = Tail(output, most);
    // The exit code, where the shell gave one for this command.
    const int exitCode = run.integration && st.found && st.prompts > run.promptsBefore ? st.exitCode : -1;
    ToolResult result;
    result.id = g_calls[g_callAt].id;
    result.name = g_calls[g_callAt].name;
    if (exitCode >= 0) result.content = "Exit code " + std::to_string(exitCode) + ".\n";
    if (!note.empty()) result.content += note + "\n";
    if (cut) result.content += "[Only the last " + std::to_string(most) + " characters.]\n";
    result.content += output.empty() ? "(no output)" : output;
    Append("[Ran" + (exitCode >= 0 ? " (exit code " + std::to_string(exitCode) + ")" : std::string()) + (note.empty() ? "" : ": " + note) +
           " " + std::to_string(output.size()) + " characters of output sent back" +
           (masked ? ", " + std::to_string(masked) + (masked == 1 ? " secret" : " secrets") + " masked" : std::string()) + ".]\n\n");
    if (exitCode >= 0) LogAction(run.sessionName, "exit", run.command, exitCode);
    else if (!note.empty()) LogAction(run.sessionName, "ended waiting", run.command);
    Answered(std::move(result));
    NextCall();
}

void OnToolTick() {
    if (!g_running.active) {
        KillTimer(g_panel, kToolTimer);
        return;
    }
    const StateOf st = SessionStateOf(g_running.session);
    const ULONGLONG now = GetTickCount64();
    if (!st.found || !st.alive) return FinishRun(st, "The session ended.");
    if (g_running.integration && st.prompts > g_running.promptsBefore) return FinishRun(st, "");
    // No marks to go by: done once the screen has been still for 2 seconds. With marks but no prompt after 10 still
    // seconds, the command has probably started another program (ssh, python, a shell) or is waiting for input.
    const std::string screen = TextOf(g_running.session, TN_TEXT_SCREEN);
    if (screen != g_running.lastScreen) {
        g_running.lastScreen = screen;
        g_running.lastChange = now;
    } else if (!g_running.integration && now - g_running.lastChange >= 2000 && now - g_running.started >= 1500) {
        return FinishRun(st, "");
    } else if (g_running.integration && now - g_running.lastChange >= 10000) {
        return FinishRun(st, "No new prompt came and the screen has been still for 10 seconds: it may still be running, "
                             "waiting for input, or inside another program (such as ssh or python), where commands go now.");
    }
    if (now - g_running.started >= kCommandTimeout)
        FinishRun(st, "It was still running after 2 minutes and was left running; this is its output so far.");
}

// Stop: the command under way is left running, and the calls left aren't run.
void StopCalls() {
    g_callsStopped = true;
    KillTimer(g_panel, kRetryTimer);
    if (g_running.active) {
        const StateOf st = SessionStateOf(g_running.session);
        FinishRun(st, "The user stopped waiting for it; it may still be running.");
    } else {
        NextCall();
    }
}

// Every call has been answered: what they came to goes back to the model, unless the user stopped, or the assistant
// has run all it may for this message and ran nothing this time.
void ContinueAfterCalls() {
    Turn back{true, "", Json()};
    back.results = std::move(g_results);
    g_turns.push_back(std::move(back));
    g_calls.clear();
    g_results.clear();
    g_callAt = 0;
    const bool stopped = g_callsStopped;
    g_callsStopped = false;
    UpdateButtons();
    if (stopped || (!g_ranAny && g_steps >= kMaxSteps)) {
        Append(stopped ? "[Stopped. Say what to do next, and the assistant carries on from here.]\n\n"
                       : "[The assistant has run " + std::to_string(kMaxSteps) + " commands for this message. Ask it to carry on.]\n\n");
        SetStatus(stopped ? "Stopped." : "Waiting for you.");
        return;
    }
    Request r = NewRequest();
    r.system = ChatSystem();
    r.effort = "medium";
    r.tools.push_back(RunCommandTool());
    r.turns = g_turns;
    if (g_job) {  // something else is being asked (such as a command suggested): carried on by the next message
        Append("[Say what to do next, and the assistant carries on from here.]\n\n");
        return;
    }
    Append(std::string(ProviderName(r.provider)) + ": ");
    if (!StartJob(r, false)) {
        Append("[Say what to do next, and the assistant carries on from here.]\n\n");
        return;
    }
    SetStatus("Sending what it came to back...");
}

void Finished() {
    std::unique_ptr<Job> job = std::move(g_job);
    if (job->thread.joinable()) job->thread.join();
    const Answer& a = job->answer;
    Settings s = LoadSettings();
    // What was found is kept, so the next request goes straight there.
    bool changed = false;
    if (!job->chosenModel.empty() && s.provider == job->request.provider && s.model().empty()) {
        s.model() = job->chosenModel;
        changed = true;
    }
    if (changed) {
        SaveSettings(s);
        ShowModel();
    }
    std::string status;
    bool ok = job->error.empty();
    const bool refused = a.stopReason == "refusal" || a.stopReason == "SAFETY" || a.stopReason == "PROHIBITED_CONTENT" ||
                         a.stopReason == "BLOCKLIST";
    if (!ok) {
        Append("\n[" + job->error + "]\n\n");
    } else if (refused) {
        ok = false;
        Append("\n[The model declined to answer this" + (a.refusalCategory.empty() ? std::string() : " (" + a.refusalCategory + ")") +
               ". Try putting it another way.]\n\n");
    } else if (a.stopReason == "max_tokens" || a.stopReason == "MAX_TOKENS" || a.stopReason == "length") {
        Append("\n[The answer reached its length limit and was cut off.]\n\n");
    }
    if (job->suggestion) {
        if (ok) {
            Json result;
            if (Json::Parse(a.text, result) && !result["command"].asString().empty()) {
                g_command = result["command"].asString();
                std::string risk = RiskyCommand(g_command);
                Append("  " + g_command + "\n" + result["explanation"].asString() + "\n" +
                       (risk.empty() ? "" : "Careful: " + risk + "\n") + "Choose \"Type it\" to put it at the prompt.\n\n");
            } else {
                Append("[The answer wasn't a command: " + a.text.substr(0, 400) + "]\n\n");
            }
        }
    } else if (ok) {
        Append(a.text.empty() ? "\n" : "\n\n");
        // An empty answer (Claude can end a turn with nothing after a tool's result) isn't kept: a provider won't take
        // an empty turn back.
        if (!a.text.empty() || !a.toolCalls.empty()) g_turns.push_back({false, a.text, a.content, {}, a.toolCalls});
        else Append("[No more to say.]\n\n");
        const std::string command = CommandFromAnswer(a.text);
        if (!command.empty()) g_command = command;
    } else if (!g_turns.empty() && g_turns.back().user && g_turns.back().results.empty()) {
        g_turns.pop_back();  // not answered: left out of the conversation
    }
    if (ok) {
        status = (a.model.empty() ? job->request.model : a.model) + " - " + std::to_string(a.inputTokens) + " in, " +
                 std::to_string(a.outputTokens) + " out";
        if (a.fellBack) status += " (another model answered after a refusal)";
    } else {
        status = job->http.stopped() ? "Stopped." : "Not answered.";
    }
    SetStatus(status);
    UpdateButtons();
    if (ok && !job->suggestion && !a.toolCalls.empty()) BeginCalls(a.toolCalls);
}

void OnUpdate() {
    if (!g_job) return;
    std::string text;
    bool finished;
    {
        std::lock_guard<std::mutex> hold(g_job->lock);
        text.swap(g_job->pending);
        finished = g_job->finished;
    }
    if (!text.empty() && !g_job->suggestion) Append(text);
    if (finished) Finished();
}

void StopJob() {
    if (g_job) g_job->http.Stop();
    else if (CallsUnderWay()) StopCalls();
}

void TypeCommand() {
    if (g_command.empty()) return;
    const std::string risk = RiskyCommand(g_command);
    if (!risk.empty()) {
        const std::wstring question = L"This command could do harm:\n\n" + Utf8ToWide(g_command) + L"\n\n" + Utf8ToWide(risk) +
                                      L"\n\nType it at the prompt anyway? It won't be run until you press Enter.";
        if (MessageBoxW(g_panel, question.c_str(), L"Termi-nous", MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2) != IDYES) return;
    }
    if (!plugin::Host()->TypeIntoActiveSession(plugin::Host()->host, g_command.c_str(), 0)) {
        plugin::Banner("It couldn't be typed into the active session.", 4000);
        return;
    }
    SetStatus("Typed at the prompt: press Enter in the terminal to run it.");
    if (plugin::MainWindow()) SetFocus(plugin::MainWindow());
}

void NewChat() {
    if (g_job || CallsUnderWay()) return;
    g_turns.clear();
    g_command.clear();
    g_noAsk = false;
    g_steps = 0;
    SetWindowTextW(g_transcript, L"");
    SetStatus("");
    UpdateButtons();
}

// --- Settings dialog

enum : WORD { kIdProvider = 200, kIdModelBox, kIdList, kIdKey, kIdKeyState, kIdForget, kIdServer, kIdServerLabel };

Provider ProviderAt(LRESULT index) { return index == 1 ? Provider::Gemini : index == 2 ? Provider::Local : Provider::Anthropic; }
int ProviderIndex(Provider p) { return p == Provider::Gemini ? 1 : p == Provider::Local ? 2 : 0; }

struct SettingsDialog {
    Settings settings;
    HWND hwnd = nullptr;
    std::vector<Model> listed;

    Provider shown = Provider::Anthropic;  // the provider whose model is in the box

    Provider Chosen() const { return ProviderAt(SendDlgItemMessageW(hwnd, kIdProvider, CB_GETCURSEL, 0, 0)); }
    void ShowKeyState() {
        std::string key, source;
        const bool have = GetKey(Chosen(), key, &source);
        SecureZeroMemory(key.data(), key.size());
        SetText(hwnd, kIdKeyState, have ? "A key is " + source + "."
                                   : Chosen() == Provider::Local ? std::string("No key: a server on this computer usually needs none.")
                                                                 : std::string("No key yet."));
        PCREDENTIALW cred = nullptr;
        const bool saved = CredReadW(KeyTarget(Chosen()).c_str(), CRED_TYPE_GENERIC, 0, &cred) != FALSE;
        if (saved) {
            SecureZeroMemory(cred->CredentialBlob, cred->CredentialBlobSize);
            CredFree(cred);
        }
        EnableWindow(GetDlgItem(hwnd, kIdForget), saved);
    }
    void ShowProvider() {
        SendDlgItemMessageW(hwnd, kIdModelBox, CB_RESETCONTENT, 0, 0);
        listed.clear();
        const Provider p = Chosen();
        shown = p;
        const std::string model = settings.ModelFor(p);
        SetText(hwnd, kIdModelBox, model.empty() ? (p == Provider::Anthropic ? DefaultModel(p, {}) : std::string()) : model);
        SendDlgItemMessageW(hwnd, kIdModelBox, CB_SETCUEBANNER, 0,
                            reinterpret_cast<LPARAM>(p == Provider::Gemini ? L"(the latest Gemini Flash)"
                                                     : p == Provider::Local ? L"(the server's first model)"
                                                                            : L""));
        // The server is a local model's alone.
        EnableWindow(GetDlgItem(hwnd, kIdServer), p == Provider::Local);
        EnableWindow(GetDlgItem(hwnd, kIdServerLabel), p == Provider::Local);
        SetText(hwnd, kIdKey, "");
        ShowKeyState();
    }
    void ListModels() {
        const Provider p = Chosen();
        std::string key = GetText(hwnd, kIdKey);
        if (key.empty() && !GetKey(p, key) && p != Provider::Local) {
            MessageBoxW(hwnd, L"Enter an API key first.", L"Termi-nous", MB_ICONINFORMATION);
            return;
        }
        // Where to ask: the provider's server; for a local model, the address given, or else Ollama's and LM Studio's.
        std::vector<Server> servers;
        const std::string serverText = GetText(hwnd, kIdServer);
        if (p != Provider::Local) {
            servers.push_back(ServerFor(p, ""));
        } else if (!serverText.empty()) {
            Server s;
            std::string why;
            if (!ParseServer(serverText, s, &why)) {
                SecureZeroMemory(key.data(), key.size());
                MessageBoxW(hwnd, Utf8ToWide("The server's address can't be used: " + why).c_str(), L"Termi-nous", MB_ICONWARNING);
                return;
            }
            servers.push_back(s);
        } else {
            for (const std::string& text : LocalServers()) {
                Server s;
                if (ParseServer(text, s)) servers.push_back(s);
            }
        }
        HCURSOR old = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
        std::string body, error;
        int status = 0;
        bool ok = false, unreachable = false;
        const Server* used = nullptr;
        for (const Server& s : servers) {
            body.clear();
            error.clear();
            status = 0;
            HttpCall call;
            ok = FetchModels(call, s, p, key, body, status, error);
            unreachable = call.unreachable();
            if (!ok && !unreachable) break;  // reached, then failed: that server's error
            used = &s;
            if (ok) break;  // it answered, well or not
        }
        SecureZeroMemory(key.data(), key.size());
        SetCursor(old);
        if (!ok || status != 200) {
            const std::string why = ok                                       ? ErrorText(p, status, body)
                                    : p == Provider::Local && unreachable ? NoLocalServer(serverText.empty(), servers.front(), error)
                                                                          : error;
            MessageBoxW(hwnd, Utf8ToWide(why).c_str(), L"Termi-nous", MB_ICONWARNING);
            return;
        }
        if (p == Provider::Local && serverText.empty() && used) SetText(hwnd, kIdServer, ServerText(*used));
        listed = ParseModels(p, body);
        if (listed.empty() && p == Provider::Local) {
            MessageBoxW(hwnd,
                        L"The server has no models yet. With Ollama, \"ollama pull\" and a model's name (such as llama3.2) "
                        L"fetches one; in LM Studio, download one and load it.",
                        L"Termi-nous", MB_ICONINFORMATION);
            return;
        }
        const std::string current = GetText(hwnd, kIdModelBox);
        SendDlgItemMessageW(hwnd, kIdModelBox, CB_RESETCONTENT, 0, 0);
        for (const Model& m : listed)
            SendDlgItemMessageW(hwnd, kIdModelBox, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(Utf8ToWide(m.id).c_str()));
        // The model in use (or the one to start with) chosen in the list, so the box and the list agree.
        const std::wstring chosen = Utf8ToWide(current.empty() ? DefaultModel(p, listed) : current);
        const LRESULT at = SendDlgItemMessageW(hwnd, kIdModelBox, CB_FINDSTRINGEXACT, static_cast<WPARAM>(-1),
                                               reinterpret_cast<LPARAM>(chosen.c_str()));
        if (at != CB_ERR) SendDlgItemMessageW(hwnd, kIdModelBox, CB_SETCURSEL, static_cast<WPARAM>(at), 0);
        else SetWindowTextW(GetDlgItem(hwnd, kIdModelBox), chosen.c_str());
        SendDlgItemMessageW(hwnd, kIdModelBox, CB_SHOWDROPDOWN, TRUE, 0);
    }
    void OnOk() {
        const Provider p = Chosen();
        const std::string server = GetText(hwnd, kIdServer);
        if (!server.empty() && p == Provider::Local) {  // kept as it is for the others, where it isn't used
            Server s;
            std::string why;
            if (!ParseServer(server, s, &why)) {
                MessageBoxW(hwnd, Utf8ToWide("The server's address can't be used: " + why).c_str(), L"Termi-nous", MB_ICONWARNING);
                SetFocus(GetDlgItem(hwnd, kIdServer));
                return;
            }
        }
        std::string key = GetText(hwnd, kIdKey);
        if (!key.empty()) {
            while (!key.empty() && (key.back() == ' ' || key.back() == '\r' || key.back() == '\n')) key.pop_back();
            const bool saved = SaveKey(p, key);
            SecureZeroMemory(key.data(), key.size());
            SetText(hwnd, kIdKey, "");
            if (!saved) {
                MessageBoxW(hwnd, L"The key couldn't be saved in Windows Credential Manager.", L"Termi-nous", MB_ICONWARNING);
                return;
            }
        }
        settings.provider = p;
        settings.model() = GetText(hwnd, kIdModelBox);
        settings.localServer = server;
        EndDialog(hwnd, IDOK);
    }
    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            auto* self = reinterpret_cast<SettingsDialog*>(lParam);
            self->hwnd = hwnd;
            CenterOnOwner(hwnd);
            for (const wchar_t* p : {L"Claude (Anthropic)", L"Gemini (Google)", L"Local model (Ollama, LM Studio)"})
                SendDlgItemMessageW(hwnd, kIdProvider, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(p));
            SendDlgItemMessageW(hwnd, kIdProvider, CB_SETCURSEL, static_cast<WPARAM>(ProviderIndex(self->settings.provider)), 0);
            SetText(hwnd, kIdServer, self->settings.localServer);
            SendDlgItemMessageW(hwnd, kIdServer, EM_SETCUEBANNER, TRUE,
                                reinterpret_cast<LPARAM>(L"Ollama's or LM Studio's, whichever answers"));
            self->ShowProvider();
            return TRUE;
        }
        auto* self = reinterpret_cast<SettingsDialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self || msg != WM_COMMAND) return FALSE;
        switch (LOWORD(wParam)) {
            case kIdProvider:
                if (HIWORD(wParam) == CBN_SELCHANGE) {
                    // What was typed for the provider shown before is kept until OK.
                    self->settings.ModelFor(self->shown) = GetText(hwnd, kIdModelBox);
                    self->ShowProvider();
                }
                return TRUE;
            case kIdList: self->ListModels(); return TRUE;
            case kIdForget:
                CredDeleteW(KeyTarget(self->Chosen()).c_str(), CRED_TYPE_GENERIC, 0);
                self->ShowKeyState();
                return TRUE;
            case IDOK: self->OnOk(); return TRUE;
            case IDCANCEL:
                SetText(hwnd, kIdKey, "");
                EndDialog(hwnd, IDCANCEL);
                return TRUE;
        }
        return FALSE;
    }
};

void EditSettings() {
    SettingsDialog d;
    d.settings = LoadSettings();
    TemplateBuilder t(L"AI Assistant Settings", WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 270, 196);
    t.Add(kStatic, L"&Provider:", kNoId, SS_LEFT, 10, 12, 50, 9);
    t.Add(kComboBox, L"", kIdProvider, WS_TABSTOP | CBS_DROPDOWNLIST, 64, 10, 196, 60);
    t.Add(kStatic, L"Se&rver:", kIdServerLabel, SS_LEFT, 10, 31, 50, 9);
    t.Add(kEditBox, L"", kIdServer, WS_TABSTOP | ES_AUTOHSCROLL, 64, 29, 196, 13, WS_EX_CLIENTEDGE);
    t.Add(kStatic, L"&Model:", kNoId, SS_LEFT, 10, 50, 50, 9);
    t.Add(kComboBox, L"", kIdModelBox, WS_TABSTOP | CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_VSCROLL, 64, 48, 136, 160);
    t.Add(kButton, L"&List models", kIdList, WS_TABSTOP | BS_PUSHBUTTON, 204, 47, 56, 14);
    t.Add(kStatic, L"API &key:", kNoId, SS_LEFT, 10, 71, 50, 9);
    t.Add(kEditBox, L"", kIdKey, WS_TABSTOP | ES_AUTOHSCROLL | ES_PASSWORD, 64, 69, 196, 13, WS_EX_CLIENTEDGE);
    t.Add(kStatic, L"", kIdKeyState, SS_LEFT, 64, 85, 196, 18);
    t.Add(kButton, L"&Forget the saved key", kIdForget, WS_TABSTOP | BS_PUSHBUTTON, 64, 105, 90, 14);
    t.Add(kStatic,
          L"A key entered here is kept in Windows Credential Manager, never in settings.json. Without one, "
          L"ANTHROPIC_API_KEY or GEMINI_API_KEY is used if set. What you send, and any terminal output you include "
          L"(secrets masked), goes to the provider. With a local model, it goes only to the server named above.",
          kNoId, SS_LEFT, 10, 125, 250, 45);
    t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 148, 174, 54, 15);
    t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 206, 174, 54, 15);
    if (DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), plugin::MainWindow(), SettingsDialog::Proc,
                                reinterpret_cast<LPARAM>(&d)) != IDOK)
        return;
    SaveSettings(d.settings);
    if (g_panel) ShowModel();
}

// "Suggest a command": the description.
struct DescribeBox {
    std::string text;
    bool withOutput = false;
    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        enum : WORD { kIdText = 300, kIdWith };
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            CenterOnOwner(hwnd);
            return TRUE;
        }
        auto* self = reinterpret_cast<DescribeBox*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self || msg != WM_COMMAND) return FALSE;
        if (LOWORD(wParam) == IDOK) {
            self->text = GetText(hwnd, kIdText);
            self->withOutput = IsDlgButtonChecked(hwnd, kIdWith) == BST_CHECKED;
            if (!self->text.empty()) EndDialog(hwnd, IDOK);
            return TRUE;
        }
        if (LOWORD(wParam) == IDCANCEL) {
            EndDialog(hwnd, IDCANCEL);
            return TRUE;
        }
        return FALSE;
    }
};

// --- The panel

LRESULT CALLBACK InputProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR) {
    const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    if (msg == WM_KEYDOWN && wParam == VK_RETURN && !shift) {
        Send();
        return 0;
    }
    if (msg == WM_CHAR && (wParam == '\r' || wParam == '\n') && !shift) return 0;
    if (msg == WM_GETDLGCODE) return DefSubclassProc(hwnd, msg, wParam, lParam) | DLGC_WANTALLKEYS;
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK PanelProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_SIZE: Layout(); return 0;
        case WM_ERASEBKGND: {
            RECT rc{};
            GetClientRect(hwnd, &rc);
            FillRect(reinterpret_cast<HDC>(wParam), &rc, g_background);
            RECT edge{rc.left, rc.top, rc.left + 1, rc.bottom};
            HBRUSH line = CreateSolidBrush(g_dim);
            FillRect(reinterpret_cast<HDC>(wParam), &edge, line);
            DeleteObject(line);
            return 1;
        }
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLOREDIT: {
            HDC dc = reinterpret_cast<HDC>(wParam);
            const HWND c = reinterpret_cast<HWND>(lParam);
            const bool plain = c == g_status || c == g_model || c == g_context || c == g_grantBox;
            SetTextColor(dc, c == g_status ? g_dim : g_text);
            SetBkColor(dc, plain ? g_bg : g_fieldBg);
            return reinterpret_cast<LRESULT>(plain ? g_background : g_field);
        }
        case WM_COMMAND: {
            switch (LOWORD(wParam)) {
                case IDCANCEL:
                case kIdClose: ClosePanel(); break;
                case kIdSend: Send(); break;
                case kIdStop: StopJob(); break;
                case kIdNew: NewChat(); break;
                case kIdType: TypeCommand(); break;
                case kIdSettings: EditSettings(); break;
                case kIdGrant:
                    if (HIWORD(wParam) == BN_CLICKED) Grant(Button_GetCheck(g_grantBox) == BST_CHECKED);
                    break;
                default: break;
            }
            return 0;
        }
        case WM_TIMER:
            if (wParam == kToolTimer) {
                OnToolTick();
            } else if (wParam == kRetryTimer) {
                KillTimer(hwnd, kRetryTimer);
                if (!g_running.active && g_callAt < g_calls.size()) NextCall();
            }
            return 0;
        case kMsgUpdate: OnUpdate(); return 0;
        case WM_MOUSEWHEEL: {
            POINT at{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ScreenToClient(hwnd, &at);
            HWND child = ChildWindowFromPointEx(hwnd, at, CWP_SKIPINVISIBLE);
            if (child && child != hwnd) return SendMessageW(child, msg, wParam, lParam);
            return 0;
        }
        case WM_DPICHANGED_AFTERPARENT:
            MakeFonts();
            Layout();
            return 0;
        default: return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

HWND Make(const wchar_t* cls, const wchar_t* text, DWORD style, int id, DWORD exStyle = 0) {
    return CreateWindowExW(exStyle, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, g_panel,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), plugin::Module(), nullptr);
}

bool MakePanel() {
    if (g_panel) return true;
    if (!g_classRegistered) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = PanelProc;
        wc.hInstance = plugin::Module();
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = kClassName;
        g_classRegistered = RegisterClassW(&wc) != 0;
    }
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);
    g_panel = CreateWindowExW(WS_EX_CONTROLPARENT, kClassName, L"AI Assistant", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0,
                              0, 0, plugin::MainWindow(), nullptr, plugin::Module(), nullptr);
    if (!g_panel) return false;
    g_model = Make(WC_STATICW, L"", SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, kIdModel);
    g_new = Make(WC_BUTTONW, L"&New chat", BS_PUSHBUTTON | WS_TABSTOP, kIdNew);
    g_settingsButton = Make(WC_BUTTONW, L"Se&ttings", BS_PUSHBUTTON | WS_TABSTOP, kIdSettings);
    g_close = Make(WC_BUTTONW, L"✕", BS_PUSHBUTTON | WS_TABSTOP, kIdClose);
    g_transcript = Make(WC_EDITW, L"", ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL | WS_TABSTOP, kIdTranscript,
                        WS_EX_CLIENTEDGE);
    SendMessageW(g_transcript, EM_SETLIMITTEXT, 0x7FFFFFFE, 0);
    g_type = Make(WC_BUTTONW, L"T&ype it", BS_PUSHBUTTON | WS_TABSTOP, kIdType);
    g_context = Make(WC_BUTTONW, L"&Include the session's output (secrets masked)", BS_AUTOCHECKBOX | WS_TABSTOP, kIdContext);
    g_grantBox = Make(WC_BUTTONW, L"", BS_AUTOCHECKBOX | WS_TABSTOP, kIdGrant);
    ShowGrant();
    g_input = Make(WC_EDITW, L"", ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_VSCROLL | WS_TABSTOP, kIdInput, WS_EX_CLIENTEDGE);
    SendMessageW(g_input, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Ask about your terminal work (Enter sends, Shift+Enter for a new line)"));
    SetWindowSubclass(g_input, InputProc, 1, 0);
    g_status = Make(WC_STATICW, L"", SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, kIdStatus);
    g_stop = Make(WC_BUTTONW, L"Sto&p", BS_PUSHBUTTON | WS_TABSTOP, kIdStop);
    g_send = Make(WC_BUTTONW, L"&Send", BS_PUSHBUTTON | WS_TABSTOP, kIdSend);
    MakeFonts();
    ApplyTheme();
    ShowModel();
    UpdateButtons();
    plugin::Host()->AddDialog(plugin::Host()->host, g_panel);
    return true;
}

void OpenPanel() {
    if (!MakePanel()) return;
    ShowModel();
    Place(true);
    Layout();
    SetFocus(g_input);
}

void SuggestCommand() {
    DescribeBox box;
    TemplateBuilder t(L"Suggest a Command", WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 260, 84);
    t.Add(kStatic, L"&What do you want to do?", kNoId, SS_LEFT, 10, 8, 240, 9);
    t.Add(kEditBox, L"", 300, WS_TABSTOP | ES_AUTOHSCROLL, 10, 20, 240, 13, WS_EX_CLIENTEDGE);
    t.Add(kButton, L"&Include the session's output (secrets masked)", 301, WS_TABSTOP | BS_AUTOCHECKBOX, 10, 40, 240, 11);
    t.Add(kButton, L"Suggest", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 138, 62, 54, 15);
    t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 196, 62, 54, 15);
    if (DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), plugin::MainWindow(), DescribeBox::Proc,
                                reinterpret_cast<LPARAM>(&box)) != IDOK)
        return;
    OpenPanel();
    Suggest(box.text, box.withOutput);
}

void ExplainOutput() {
    OpenPanel();
    if (g_job || CallsUnderWay()) return;
    Send("Explain this output. If there is an error, say what caused it and how to fix it.", true);
}

// --- The plugin

int Load(const TnHostApi* host, char*, size_t) {
    plugin::Host() = host;
    return 1;
}

void Unload() {
    if (g_panel) {
        KillTimer(g_panel, kToolTimer);
        KillTimer(g_panel, kRetryTimer);
    }
    g_running = Running();
    g_calls.clear();
    g_results.clear();
    g_callAt = 0;
    g_grant = 0;
    g_grantName.clear();
    if (g_job) {
        g_job->http.Stop();
        if (g_job->thread.joinable()) g_job->thread.join();
        g_job.reset();
    }
    if (g_panel) {
        if (g_width) plugin::Host()->SetSidePanel(plugin::Host()->host, "assistant", nullptr, 0);
        plugin::Host()->RemoveDialog(plugin::Host()->host, g_panel);
        RemoveWindowSubclass(g_input, InputProc, 1);
        DestroyWindow(g_panel);
    }
    g_panel = g_model = g_new = g_settingsButton = g_close = g_transcript = g_type = g_context = g_input = g_status = g_stop =
        g_send = g_grantBox = nullptr;
    g_width = 0;
    for (HGDIOBJ* o : {reinterpret_cast<HGDIOBJ*>(&g_font), reinterpret_cast<HGDIOBJ*>(&g_mono),
                       reinterpret_cast<HGDIOBJ*>(&g_background), reinterpret_cast<HGDIOBJ*>(&g_field)}) {
        if (*o) DeleteObject(*o);
        *o = nullptr;
    }
    if (g_classRegistered) UnregisterClassW(kClassName, plugin::Module());
    g_classRegistered = false;
    g_turns.clear();
    g_command.clear();
    plugin::Host() = nullptr;
}

void Commands(void* context, void (*add)(void*, const TnCommand*)) {
    const TnCommand open{"open", "AI Assistant", "ctrl+shift+x"};
    add(context, &open);
    const TnCommand suggest{"suggest", "AI: Suggest a Command...", nullptr};
    add(context, &suggest);
    const TnCommand explain{"explain", "AI: Explain the Last Command's Output", nullptr};
    add(context, &explain);
    const TnCommand grant{"grant", "AI: Let the Assistant Run Commands in This Session", nullptr};
    add(context, &grant);
    const TnCommand revoke{"revoke", "AI: Stop the Assistant Running Commands", nullptr};
    add(context, &revoke);
    const TnCommand settings{"settings", "AI Assistant Settings...", nullptr};
    add(context, &settings);
}

void RunCommand(const char* id) {
    const std::string c = id;
    if (c == "open") {
        if (g_width && g_panel && GetFocus() && IsChild(g_panel, GetFocus())) ClosePanel();
        else OpenPanel();
    } else if (c == "suggest") {
        SuggestCommand();
    } else if (c == "explain") {
        ExplainOutput();
    } else if (c == "settings") {
        EditSettings();
    } else if (c == "grant") {
        OpenPanel();
        Grant(true);
    } else if (c == "revoke") {
        Grant(false);
    }
}

void ShowSettings(void*) { EditSettings(); }

void SettingsChanged() {
    if (!g_panel) return;
    ApplyTheme();
    ShowModel();
}

const TnPlugin kPlugin = {
    TN_PLUGIN_API_VERSION,
    "assistant",
    "AI Assistant",
    "A chat with Claude, Gemini or a local model (Ollama, LM Studio) beside the terminal, that can be shown the session's "
    "output with secrets masked, suggest commands for you to run, and run commands itself in a session you let it use, "
    "each one approved by you first.",
    "1.0",
    Load,
    nullptr,
    Unload,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    Commands,
    RunCommand,
    ShowSettings,
    nullptr,
    SettingsChanged,
    nullptr,
};

}  // namespace

extern "C" TN_PLUGIN_EXPORT const TnPlugin* TnGetPlugin(void) { return &kPlugin; }
