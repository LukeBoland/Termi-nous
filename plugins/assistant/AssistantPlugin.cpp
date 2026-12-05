// The AI Assistant plugin: a chat with Claude (Anthropic), Gemini (Google) or a local model (Ollama, LM Studio) in a
// panel beside the terminal, that can be shown the active session's output with secrets masked; commands suggested
// from a description, typed at the prompt for the user to run (never run by the assistant); and its settings, with the
// API key kept in Windows Credential Manager.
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
#include <uxtheme.h>
#include <wincred.h>
#include <windowsx.h>

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "uxtheme.lib")
#pragma comment(lib, "comctl32.lib")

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

enum : int {
    kIdTranscript = 100, kIdInput, kIdSend, kIdStop, kIdNew, kIdType, kIdSettings, kIdClose, kIdContext, kIdStatus, kIdModel,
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

HWND g_panel, g_model, g_new, g_settingsButton, g_close, g_transcript, g_type, g_context, g_input, g_status, g_stop, g_send;
HFONT g_font, g_mono;
HBRUSH g_background, g_field;
COLORREF g_bg, g_fieldBg, g_text, g_dim;
bool g_classRegistered = false;
int g_width = 0;

std::vector<Turn> g_turns;  // the conversation
std::string g_command;      // the last command suggested, for "Type it"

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

void Append(const std::string& text) {
    const int end = GetWindowTextLengthW(g_transcript);
    SendMessageW(g_transcript, EM_SETSEL, end, end);
    SendMessageW(g_transcript, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(ForEdit(text).c_str()));
    SendMessageW(g_transcript, EM_SCROLLCARET, 0, 0);
}

void SetStatus(const std::string& text) { SetWindowTextW(g_status, Utf8ToWide(text).c_str()); }

void UpdateButtons() {
    const bool busy = g_job != nullptr;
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
    for (HWND b : {g_new, g_settingsButton, g_close, g_type, g_stop, g_send, g_context})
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
    for (HWND h : {g_model, g_new, g_settingsButton, g_close, g_type, g_context, g_status, g_stop, g_send, g_input})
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
    MoveWindow(g_transcript, pad, y, w - 2 * pad, std::max(10, optionsTop - gap - y), TRUE);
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
};

SessionInfo ActiveSession() {
    SessionInfo info;
    plugin::Host()->GetActiveSession(plugin::Host()->host, &info, [](void* c, const TnActiveSession* s) {
        auto* i = static_cast<SessionInfo*>(c);
        i->any = true;
        i->kind = s->kind ? s->kind : "";
        i->profile = s->profileName ? s->profileName : "";
        i->folder = s->workingDirectory ? s->workingDirectory : "";
    });
    return info;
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
    const size_t most = LoadSettings().provider == Provider::Local ? kMaxLocalContext : kMaxContext;
    if (got.text.size() > most) got.text = got.text.substr(got.text.size() - most);
    text = RedactSecrets(got.text, &masked);
    return true;
}

std::string ChatSystem() {
    return "You are the assistant built into Termi-nous, a terminal for Windows with tabs for PowerShell, Command Prompt, "
           "WSL, SSH, serial, telnet and more. Help with terminal work: commands, errors, scripts and tools. Be brief and "
           "practical. Put a command the user could run in a fenced code block, one command per block, written for "
           "their shell. You can't run anything yourself: the user runs what you suggest. Terminal output the user "
           "shares has secrets masked as [REDACTED]; never ask for them. " +
           SessionLine(ActiveSession());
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
void Send(const std::string& given = std::string(), bool withOutput = false) {
    if (g_job) return;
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
    r.system = ChatSystem();
    r.effort = "medium";
    r.turns = g_turns;
    r.turns.push_back({true, message, Json()});
    Append("You: " + text + "\n\n" + ProviderName(r.provider) + ": ");
    if (!StartJob(r, false)) return;
    g_turns.push_back({true, message, Json()});
    SetWindowTextW(g_input, L"");
    // Some models think a while before the first word: the status says it is coming.
    SetStatus(note.empty() ? "Waiting for the answer..." : note + " Waiting for the answer...");
}

// A command from a description, typed by "Type it".
void Suggest(const std::string& description, bool withOutput) {
    if (g_job) return;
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
        Append("\n\n");
        g_turns.push_back({false, a.text, a.content});
        const std::string command = CommandFromAnswer(a.text);
        if (!command.empty()) g_command = command;
    } else if (!g_turns.empty() && g_turns.back().user) {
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
    if (g_job) return;
    g_turns.clear();
    g_command.clear();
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
            const bool plain = c == g_status || c == g_model || c == g_context;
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
                default: break;
            }
            return 0;
        }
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
    if (g_job) return;
    Send("Explain this output. If there is an error, say what caused it and how to fix it.", true);
}

// --- The plugin

int Load(const TnHostApi* host, char*, size_t) {
    plugin::Host() = host;
    return 1;
}

void Unload() {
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
        g_send = nullptr;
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
    "output with secrets masked, and commands suggested from a description and typed at the prompt for you to run.",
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
