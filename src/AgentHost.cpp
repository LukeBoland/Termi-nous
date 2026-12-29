// AppWindow as what AI agents control: their operations (AgentAccess.h), done on the window's thread, and what the user
// sees of them: codes, questions, the marks in the tab bar, and the box that turns access on and off.
#include <windows.h>
#include <bcrypt.h>
#include <commctrl.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>

#include "AgentBox.h"
#include "AgentPipe.h"
#include "AppWindow.h"
#include "Elevated.h"
#include "ErrorLog.h"
#include "HostLookup.h"
#include "Secrets.h"
#include "Utf.h"

namespace tn {

using agent::Agent;
using agent::Fail;
using agent::Op;
using agent::Outcome;
using agent::Question;

namespace {

constexpr int kAskMs = 60 * 1000;     // for the user to answer a question
constexpr DWORD kPauseMs = 50;        // between looks at something waited for
constexpr DWORD kDoneMs = 5 * 1000;   // for an operation, unless it has opened a box that waits for the user
constexpr uint64_t kBusyMs = 5 * 1000;  // for a box to close: Windows keeps the window from being used while it starts an administrator session
constexpr uint64_t kQuietMs = 1000;   // without output: "quiet"
constexpr uint64_t kNoMarksMs = 10 * 1000;  // without output or a prompt marked: the shell doesn't mark them
constexpr uint32_t kMarkColor = 0xB45309;

struct Task {
    enum class Step { Waiting, Running, Done, Dropped };
    std::function<void()> work;
    Step step = Step::Waiting;
};

// What an agent last did to a pane, for waiting for what came of it.
struct Seen {
    uint32_t prompts = 0;
    std::string cursor;
    bool typed = false;
};

std::string Utf8(const std::u32string& s) { return WideToUtf8(U32ToWide(s)); }

std::string Lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

bool Contains(const std::string& text, const std::string& part) { return Lower(text).find(Lower(part)) != std::string::npos; }

Json List(const std::vector<std::string>& items) {
    Json out = Json::MakeArray();
    for (const std::string& i : items) out.push(i);
    return out;
}

Json Id(uint64_t id) { return Json(static_cast<double>(id)); }
uint64_t IdOf(const Json& j) { return static_cast<uint64_t>(j.asNumber(0)); }

Outcome NoPane(uint64_t id) { return Fail("no_such_pane", "There is no pane " + std::to_string(id) + " (any more). Use list to see those there are."); }

// The question isn't asked again once the user has said yes to this very text.
std::optional<Outcome> Leave(const std::string& allowed, const std::string& key, const std::string& always, const std::string& text) {
    if (allowed == text) return std::nullopt;
    Outcome out;
    out.question = Question{key, text, always};
    return out;
}

}  // namespace

struct AppWindow::AgentState {
    AgentState() : access([](void* data, size_t size) {
        return BCryptGenRandom(nullptr, static_cast<PUCHAR>(data), static_cast<ULONG>(size), BCRYPT_USE_SYSTEM_PREFERRED_RNG) >= 0;
    }) {}

    agent::Access access;
    std::unique_ptr<agent::PipeServer> pipe;
    HWND window = nullptr;

    std::mutex mutex;
    std::condition_variable changed;
    std::deque<std::shared_ptr<Task>> tasks;
    bool stopping = false;
    std::mutex asking;  // one question at a time

    // The window's thread only.
    std::vector<std::string> shownNames;
    std::unique_ptr<AgentBox> codeBox, questionBox;
    std::map<uint64_t, uint64_t> opened;                     // pane -> the agent that opened it
    std::map<std::pair<uint64_t, uint64_t>, Seen> seen;      // agent, pane

    // Has `work` done on the window's thread. It must own all it uses: it may still be running after this has returned
    // Running (a box it opened waits for the user).
    Task::Step OnWindow(std::function<void()> work, DWORD milliseconds) {
        auto task = std::make_shared<Task>();
        task->work = std::move(work);
        std::unique_lock<std::mutex> lock(mutex);
        if (stopping) return Task::Step::Dropped;
        tasks.push_back(task);
        PostMessageW(window, WM_APP_AGENT, 0, 0);
        changed.wait_for(lock, std::chrono::milliseconds(milliseconds), [&] { return stopping || task->step == Task::Step::Done; });
        if (task->step == Task::Step::Waiting) task->step = Task::Step::Dropped;
        return task->step;
    }
};

void AppWindow::RunAgentTasks() {
    const std::shared_ptr<AgentState> state = agents_;
    if (!state) return;
    for (;;) {
        std::shared_ptr<Task> task;
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            if (state->tasks.empty() || state->stopping) return;
            task = state->tasks.front();
            state->tasks.pop_front();
            if (task->step == Task::Step::Dropped) continue;
            task->step = Task::Step::Running;
        }
        Guarded("Doing what an AI agent asked", task->work);
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            task->step = Task::Step::Done;
        }
        state->changed.notify_all();
    }
}

void AppWindow::ApplyAgentAccess() {
    if (settings_.agentAccess == (agents_ != nullptr)) return;
    if (!settings_.agentAccess) {
        StopAgents();
        PluginMarksChanged();
        return;
    }
    auto state = std::make_shared<AgentState>();
    state->window = hwnd_;
    // The hooks run on the pipe's threads, which StopAgents waits for, so `this` and `raw` outlive them.
    AgentState* raw = state.get();
    state->pipe = std::make_unique<agent::PipeServer>([this, raw](const std::string& request, const std::function<bool()>& connected) {
        agent::Hooks hooks;
        hooks.now = [] { return GetTickCount64(); };
        hooks.pause = [raw, &connected] { return raw->pipe->Pause(kPauseMs) && connected(); };
        hooks.run = [this, raw, &connected](const Agent& by, const Op& op, const std::string& allowed) {
            const uint64_t until = GetTickCount64() + kBusyMs;
            for (;;) {
                auto out = std::make_shared<Outcome>(Fail("failed", "Something went wrong in Termi-nous. Its error log has more."));
                switch (raw->OnWindow([this, out, by, op, allowed] { *out = DoForAgent(by, op, allowed); }, kDoneMs)) {
                    case Task::Step::Done:
                        if (out->error == "busy" && GetTickCount64() < until && raw->pipe->Pause(kPauseMs) && connected() &&
                            raw->access.IsIn(by.id, GetTickCount64())) continue;
                        return *out;
                    case Task::Step::Running: {
                        Outcome unfinished;
                        unfinished.result.set("finished", false);
                        unfinished.result.set("note", "It was started, and isn't finished: most likely a box in Termi-nous waits for the user. Tell them.");
                        return unfinished;
                    }
                    default: return Fail("busy", "Termi-nous didn't get to it, so it wasn't done. Try again in a moment.");
                }
            }
        };
        hooks.showCode = [this, raw](const std::string& id, const std::string& name, const std::string& code, std::string& why) {
            auto problem = std::make_shared<std::string>("it is busy");
            const auto step = raw->OnWindow([this, raw, id, name, code, problem] {
                AgentBox::Contents c;
                c.title = L"Termi-nous: connect an AI agent?";
                c.text = L"An AI agent calling itself \"" + Utf8ToWide(name) +
                         L"\" wants to control Termi-nous: read your sessions, type into them, and change settings.\n\n"
                         L"If you asked it to, type or paste this code to the agent, where you talk to it. If not, choose Don't Connect.";
                c.code = code;
                c.buttons = {L"Don't Connect", L"Copy Code"};
                c.lifeMs = static_cast<unsigned>(agent::Access::kCodeMs);
                raw->codeBox = std::make_unique<AgentBox>(hInstance_, ActiveMonitorForPlugins(), std::move(c),
                                                          [raw, id](int) { raw->access.EndRequest(id, GetTickCount64()); });
                *problem = raw->codeBox->shown() ? std::string() : WideToUtf8(raw->codeBox->problem());
            }, kDoneMs);
            if (step == Task::Step::Running) return false;  // `problem` may be being written
            why = *problem;
            return step == Task::Step::Done && why.empty();
        };
        hooks.hideCode = [raw](const std::string&) { raw->OnWindow([raw] { raw->codeBox.reset(); }, kDoneMs); };
        hooks.agentsChanged = [this, raw] { raw->OnWindow([this] { ShowAgentMarks(); }, kDoneMs); };
        hooks.ask = [this, raw, &connected](const Agent& by, const Question& question) {
            std::lock_guard<std::mutex> one(raw->asking);
            auto answer = std::make_shared<std::atomic<int>>(-1);
            const auto step = raw->OnWindow([this, raw, by, question, answer] {
                AgentBox::Contents c;
                c.title = L"Termi-nous: may an AI agent do this?";
                // The first line is the question; the rest, such as what would be typed, goes in a box that scrolls.
                const size_t end = question.text.find('\n');
                c.text = L"The AI agent \"" + Utf8ToWide(by.name) + L"\" wants to " + Utf8ToWide(question.text.substr(0, end));
                if (end != std::string::npos) c.detail = Utf8ToWide(question.text.substr(end + 1));
                c.buttons = {L"Don't Allow", L"Allow Once", Utf8ToWide(question.always) + L" Until It Disconnects"};
                c.lifeMs = kAskMs;
                raw->questionBox = std::make_unique<AgentBox>(hInstance_, ActiveMonitorForPlugins(), std::move(c), [answer](int b) { *answer = b; });
                if (!raw->questionBox->shown()) *answer = 0;
            }, kDoneMs);
            if (step == Task::Step::Dropped) return 0;
            const uint64_t until = GetTickCount64() + kAskMs + 2000;
            while (*answer < 0 && GetTickCount64() < until && raw->access.IsIn(by.id, GetTickCount64()))
                if (!raw->pipe->Pause(kPauseMs) || !connected()) break;
            const int got = *answer;
            raw->OnWindow([raw] { raw->questionBox.reset(); }, kDoneMs);
            return std::max(got, 0);
        };
        return agent::Serve(request, raw->access, hooks);
    });
    std::string error;
    if (!state->pipe->Start(agent::PipeName(), error)) {
        ShowErrorBanner("AI agents can't connect: " + error, 6000, HelpAt{"AI agents"});
        return;
    }
    agents_ = std::move(state);
}

void AppWindow::StopAgents() {
    if (!agents_) return;
    const std::shared_ptr<AgentState> state = std::move(agents_);
    agents_ = nullptr;
    state->access.RemoveAll();
    {
        std::lock_guard<std::mutex> lock(state->mutex);
        state->stopping = true;
    }
    state->changed.notify_all();
    state->pipe->Stop();
    state->codeBox.reset();
    state->questionBox.reset();
}

void AppWindow::ShowAgentMarks() {
    if (!agents_) return;
    std::vector<std::string> names;
    for (const Agent& a : agents_->access.Agents(GetTickCount64())) names.push_back(a.name);
    if (names == agents_->shownNames) return;
    if (names.size() > agents_->shownNames.size())
        ShowStatusBanner("The AI agent " + names.back() + " is connected and can control Termi-nous. Click here to see or disconnect it.", 8000,
                         [this] { ShowAgentAccess(); });
    else ShowStatusBanner("An AI agent was disconnected", 4000);
    agents_->shownNames = names;
    PluginMarksChanged();
    // And where it shows with the panel away.
    std::string tip = names.empty() ? "Termi-nous" : "Termi-nous - AI agents connected: ";
    for (size_t i = 0; i < names.size(); ++i) tip += (i ? ", " : "") + names[i];
    nid_.uFlags = NIF_TIP;
    wcsncpy_s(nid_.szTip, Utf8ToWide(tip).c_str(), _TRUNCATE);
    if (trayAdded_) Shell_NotifyIconW(NIM_MODIFY, &nid_);
}

void AppWindow::AddAgentMarks() {
    if (!agents_) return;
    for (const std::string& name : agents_->shownNames) renderState_.barMarks.push_back({"", "agent", L"AI agent: " + Utf8ToWide(name), kMarkColor, {}});
}

void AppWindow::ShowAgentAccess() {
    enum { kOn = 100, kOff, kCopy, kFirst = 200 };
    std::vector<std::pair<int, std::wstring>> links;
    std::vector<Agent> in;
    std::wstring instruction = L"AI agents can't connect to Termi-nous", content =
        L"With access on, an AI agent on this PC, running as you, can ask to control Termi-nous. Each one needs a code that Termi-nous shows "
        L"you and you type to the agent, and is asked about before it types into a production or administrator session.";
    if (agents_) {
        in = agents_->access.Agents(GetTickCount64());
        instruction = in.empty() ? L"AI agents can ask to connect; none is connected" : L"AI agents connected: " + std::to_wstring(in.size());
        for (size_t i = 0; i < in.size(); ++i) links.push_back({kFirst + static_cast<int>(i), L"Disconnect " + Utf8ToWide(in[i].name)});
        links.push_back({kCopy, L"Copy what to tell your agent"});
        links.push_back({kOff, in.empty() ? L"Turn access off" : L"Disconnect all, and turn access off"});
    } else {
        links.push_back({kOn, L"Turn access on"});
    }
    const int pressed = AskWithLinks(hwnd_, L"AI Agent Access", instruction, content, links, TDCBF_CLOSE_BUTTON);
    if (pressed == kOn || pressed == kOff) {
        // Off at once, even if it can't be saved.
        settings_.agentAccess = pressed == kOn;
        std::string error;
        const bool saved = UpdateSettingsFile({{"agentAccess", settings_.agentAccess}}, &error);
        ApplyAgentAccess();
        if (!saved) ShowErrorBanner("The settings could not be saved: " + error, 6000, kHelpSettingsFile);
        else if (pressed == kOff) ShowStatusBanner("AI agents can't connect any more", 4000);
        else if (agents_) ShowAgentAccess();  // for what to tell the agent
    } else if (pressed == kCopy) {
        std::wstring self(32768, L'\0');
        self.resize(GetModuleFileNameW(nullptr, self.data(), static_cast<DWORD>(self.size())));
        SetClipboardText(L"You can control my terminal, Termi-nous. Run this and follow what it prints: & \"" +
                         self.substr(0, self.find_last_of(L'\\') + 1) + L"termi-nous-agent.exe\" help");
        ShowStatusBanner("Copied. Paste it where you talk to your agent.", 6000);
    } else if (pressed >= kFirst && static_cast<size_t>(pressed - kFirst) < in.size() && agents_) {
        agents_->access.Remove(in[static_cast<size_t>(pressed - kFirst)].id);
        ShowAgentMarks();
    }
}

// --- The operations

void AppWindow::PutTabInFront(uint64_t id) {
    for (size_t i = 0; i < tabs_.size(); ++i)
        if (tabs_[i]->id == id && i != activeTab_) {
            SwitchToTab(i);
            InvalidateBar();
            return;
        }
}

// Many of the program's own functions act on the pane in front. The pane is put there for `work`, and with `putBack`
// what was in front comes back afterwards, before anything is painted or typed, unless a list has been opened over it.
void AppWindow::WithPaneInFront(uint64_t pane, bool putBack, const std::function<void()>& work) {
    Tab* tab = nullptr;
    PaneSession* p = FindPaneById(pane, &tab);
    if (!p) return;
    const uint64_t before = ActiveTab() ? ActiveTab()->id : 0, paneTab = tab->id;
    const uint64_t paneBefore = tab->activePane ? tab->activePane->id() : 0;
    PutTabInFront(paneTab);
    tab->activePane = p;
    work();
    if (putBack && renderState_.overlay == OverlayMode::None) {
        PutTabInFront(before);
        if (PaneSession* was = FindPaneById(paneBefore, &tab); was && tab->id == paneTab) tab->activePane = was;
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

Outcome AppWindow::DoForAgent(const Agent& by, const Op& op, const std::string& allowed) {
    if (!agents_) return Fail("not_paired", "Agent access was turned off.");
    const std::string& name = op.name;
    if (name == "list") return AgentSessions(by);
    if (name == "read") {
        PaneSession* pane = FindPaneById(IdOf(op.args["pane"]));
        if (!pane) return NoPane(IdOf(op.args["pane"]));
        if (pane->embeddedWindow()) return Fail("no_text", "That pane shows another window (a remote screen or a web page), which has no text to read.");
        Seen& seen = agents_->seen[{by.id, pane->id()}];
        const std::string what = op.args["what"].asString("new");
        if (what != "new" && what != "screen" && what != "last_output") return Fail("bad_request", "read: what must be new, screen or last_output");
        Outcome out;
        if (what == "last_output") {
            std::string text;
            int which = 0;
            if (!PaneTextForPlugins(pane, TN_TEXT_LAST_OUTPUT, text, which))
                return Fail("no_text", "There is no command with output there that the shell has marked. Use read without \"what\".");
            text = RedactSecrets(text);
            std::erase(text, '\r');
            if (text.size() > agent::kMaxRead) {
                text.erase(0, text.size() - agent::kMaxRead);
                if (const size_t line = text.find('\n'); line != std::string::npos) text.erase(0, line + 1);
                else while (!text.empty() && (static_cast<unsigned char>(text[0]) & 0xC0) == 0x80) text.erase(0, 1);
                out.result.set("cut", true);
            }
            out.result.set("text", text);
            out.result.set("exit_code", pane->terminal().lastExitCode());
            return out;
        }
        std::string since = op.args["since"].asString();
        if (since == "last") since = seen.cursor;
        const agent::PaneText got = agent::ReadPane(pane->terminal(), since, op.args["max_lines"].asInt(agent::kDefaultLines), what == "screen");
        seen.cursor = got.cursor;
        out.result.set("cursor", got.cursor);
        if (got.unchanged) {
            out.result.set("unchanged", true);
            return out;
        }
        out.result.set("text", got.text);
        out.result.set("whole", got.whole);
        if (got.omitted > 0) out.result.set("omitted_lines", static_cast<double>(got.omitted));
        if (pane->terminal().altScreen()) out.result.set("full_screen", true);
        return out;
    }
    if (name == "wait" || name == "_wait" || name == "_run") return AgentWait(by, op);
    if (name == "status") {
        Outcome out;
        out.result.set("agent", by.name);
#ifdef TERMINOUS_VERSION  // Visual Studio's own project doesn't have it
        out.result.set("version", TERMINOUS_VERSION);
#endif
        out.result.set("panel_open", !dismissed_);
        out.result.set("front_pane", ActivePane() ? Id(ActivePane()->id()) : Json());
        out.result.set("message", RedactSecrets(renderState_.statusBanner));
        return out;
    }
    if (name == "profiles") {
        Outcome out;
        Json list = Json::MakeArray();
        for (const Profile& p : settings_.profiles) {
            const std::string section = SectionNameFor(p), filter = op.args["filter"].asString();
            if (p.hidden || !(Contains(p.name, filter) || Contains(section, filter) || Contains(p.kind, filter))) continue;
            Json j = Json::MakeObject();
            j.set("name", p.name);
            j.set("id", p.guid);
            j.set("section", section);
            j.set("kind", p.kind);
            if (!p.plugin.empty()) j.set("plugin", p.plugin);
            if (p.production) j.set("production", true);
            if (p.chooseVariant) j.set("needs_variant", true);
            if (p.elevatable != ElevatedShell::None) j.set("can_be_elevated", true);
            list.push(std::move(j));
        }
        out.result.set("profiles", list);
        return out;
    }
    if (name == "settings") return AgentSettings(op, allowed);
    if (name == "hosts") return AgentHosts(op, allowed);
    if (name == "plugins") return AgentPlugins(op, allowed);
    if (name == "actions") return AgentAction(by, op, allowed);
    if (name == "workspaces") {
        Outcome out;
        out.result.set("workspaces", List(WorkspaceNames(LoadWorkspaceBook())));
        return out;
    }

    // The rest changes something, which the user couldn't do either while a box waits for them.
    if (!IsWindowEnabled(hwnd_)) return Fail("busy", "A box in Termi-nous, or Windows asking for administrator approval, waits for the user. Tell them, and try again once it is closed.");
    if (name == "open" || name == "split") return AgentOpen(by, op, allowed);
    if (name == "close" || name == "pop_out" || name == "put_back") return AgentClose(by, op, allowed);
    if (name == "type" || name == "keys" || name == "run") return AgentType(by, op, allowed);
    if (name == "action") return AgentAction(by, op, allowed);
    if (name == "set" || name == "reload") return AgentSettings(op, allowed);
    if (name == "save_host" || name == "remove_host") return AgentHosts(op, allowed);
    if (name == "menu") return AgentPlugins(op, allowed);
    if (name == "focus") {
        const uint64_t id = IdOf(op.args["pane"]);
        if (!FindPaneById(id)) return NoPane(id);
        for (auto& win : detached_)
            if (PaneSession* p = win->FindPane(id)) {
                win->tab()->activePane = p;
                win->Repaint();
                SetForegroundWindow(win->hwnd());
                return {};
            }
        WithPaneInFront(id, false, [this] { SummonPanel(); });
        return {};
    }
    if (name == "rename") {
        const uint64_t id = IdOf(op.args["tab"]);
        std::string title = agent::Spelled(op.args["title"].asString());
        if (title.size() > 200) return Fail("bad_request", "rename: the title is over 200 bytes");
        for (auto& tab : tabs_)
            if (tab->id == id) {
                tab->title = title;
                InvalidateBar();
                InvalidateRect(hwnd_, nullptr, FALSE);
                return {};
            }
        for (auto& win : detached_)
            if (win->tab() && win->tab()->id == id) {
                win->tab()->title = title;
                win->UpdateTitle();
                win->Repaint();
                return {};
            }
        return Fail("no_such_tab", "There is no tab " + std::to_string(id) + " (any more). Use list to see those there are.");
    }
    if (name == "workspace") {
        const std::string what = op.args["do"].asString(), which = op.args["name"].asString();
        if (what != "open" && what != "save" && what != "delete") return Fail("bad_request", "workspace: do must be open, save or delete");
        const bool there = FindWorkspace(LoadWorkspaceBook(), which) != nullptr;
        if (what != "save" && !there) return Fail("no_such_workspace", "There is no workspace by that name. Use workspaces to see them.");
        if (what == "save" && CleanWorkspaceName(which).empty()) return Fail("bad_request", "workspace: a name has up to 80 characters and no quotation marks");
        if (auto ask = Leave(allowed, "workspace:" + what, what == "open" ? "Allow Every Open" : what == "save" ? "Allow Every Save" : "Allow Every Delete", what + " the workspace \"" + agent::Spelled(which) + "\"" +
                                          (what == "save" ? there ? ", replacing the one there is" : " from the open sessions" : ""))) return *ask;
        if (what == "open") {
            const uint64_t front = ActiveTab() ? ActiveTab()->id : 0;
            OpenNamedWorkspace(which);
            PutTabInFront(front);
        } else if (what == "save") {
            SaveNamedWorkspace(which);
        } else {
            DeleteNamedWorkspace(which);
        }
        Outcome out;
        out.result.set("message", renderState_.statusBanner);
        return out;
    }
    return Fail("bad_request", "There is no operation called " + name);
}

Outcome AppWindow::AgentSessions(const Agent& by) {
    Json tabs = Json::MakeArray();
    const auto add = [&](Tab& tab, bool front, bool poppedOut) {
        Json t = Json::MakeObject();
        t.set("tab", Id(tab.id));
        t.set("title", RedactSecrets(tab.EffectiveTitle()));
        t.set("section", tab.section);
        if (front) t.set("in_front", true);
        if (poppedOut) t.set("popped_out", true);
        if (tab.broadcastInput) t.set("broadcast", true);
        std::vector<PaneSession*> panes;
        CollectPanes(tab.root.get(), panes);
        Json list = Json::MakeArray();
        for (PaneSession* p : panes) {
            SessionState s;
            SessionStateForPlugins(p->id(), s);
            Json j = Json::MakeObject();
            j.set("pane", Id(p->id()));
            j.set("title", RedactSecrets(p->DisplayTitle()));
            j.set("profile", p->profile().name);
            j.set("kind", p->profile().kind);
            if (!s.workingDirectory.empty()) j.set("folder", s.workingDirectory);
            j.set("size", std::to_string(p->terminal().cols()) + "x" + std::to_string(p->terminal().rows()));
            if (p == tab.activePane && panes.size() > 1) j.set("active", true);
            if (p->profile().production) j.set("production", true);
            if (p->isElevated() || p->profile().elevated != ElevatedShell::None || IsProcessElevated()) j.set("elevated", true);
            if (p->embeddedWindow()) j.set("no_text", true);
            if (!p->isAlive()) j.set("ended", p->exitCode());
            else if (s.atPrompt >= 0) j.set("at_prompt", s.atPrompt == 1);
            if (const auto opened = agents_->opened.find(p->id()); opened != agents_->opened.end() && opened->second == by.id) j.set("opened_by_you", true);
            list.push(std::move(j));
        }
        t.set("panes", list);
        tabs.push(std::move(t));
    };
    NumberTabs(tabs_);
    for (size_t i = 0; i < tabs_.size(); ++i) add(*tabs_[i], i == activeTab_, false);
    for (auto& win : detached_)
        if (win->tab()) add(*win->tab(), false, true);
    Outcome out;
    out.result.set("tabs", tabs);
    return out;
}

Outcome AppWindow::AgentOpen(const Agent& by, const Op& op, const std::string& allowed) {
    const std::string wanted = op.args["profile"].asString();
    const uint64_t from = IdOf(op.args["pane"]);
    const bool split = op.name == "split";
    PaneSession* source = split ? FindPaneById(from) : nullptr;
    if (split && !source) return NoPane(from);
    if (split && std::any_of(detached_.begin(), detached_.end(), [&](const auto& w) { return w->OwnsPane(from); }))
        return Fail("popped_out", "That pane is in a window of its own. Use put_back first.");
    const Profile* found = wanted.empty() ? split ? &source->profile() : &settings_.DefaultProfile() : settings_.FindProfile(wanted);
    if (!found) return Fail("no_such_profile", "There is no profile by that name or id. Use profiles to see them.");
    Profile profile = *found;
    const std::string shown = agent::Spelled(profile.name);

    if (split && profile.elevated != ElevatedShell::None) return Fail("refused", "An administrator session can't be split by an agent. Use open with elevated.");
    if (op.args["elevated"].asBool()) {
        if (profile.elevatable == ElevatedShell::None) return Fail("refused", shown + " can't be opened as administrator.");
        if (auto ask = Leave(allowed, "open-elevated", "Allow Admin Shells", "open " + shown + " as administrator")) return *ask;
    } else if (profile.production) {
        if (auto ask = Leave(allowed, "open-production:" + profile.name, "Allow Opening It", "open a session on a PRODUCTION system: " + shown)) return *ask;
    }
    if (const std::string variant = op.args["variant"].asString(); !variant.empty()) {
        profile.variant = variant;
        if (plugins_ && !plugins_->VariantChosen(profile.plugin, profile.pluginProfile, profile.variant)) return Fail("cancelled", "The plugin or the user decided not to start it.");
        if (profile.variantIsFolder) profile.startingDirectory = profile.variant;
    } else if (profile.chooseVariant && profile.variant.empty()) {
        std::string choices;
        const auto variants = plugins_ ? plugins_->Variants(profile.plugin, profile.pluginProfile) : std::vector<PluginManager::MenuItem>{};
        for (size_t i = 0; i < variants.size() && i < 30; ++i) choices += (i ? "; " : " ") + variants[i].id + " (" + variants[i].label + ")";
        return Fail("needs_variant", shown + " needs a variant, one of:" + (choices.empty() ? " none there are now" : choices));
    }
    if (const std::string dir = op.args["dir"].asString(); !dir.empty()) {
        const DWORD attributes = GetFileAttributesW(Utf8ToWide(dir).c_str());
        if (profile.kind == "local" && (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY)))
            return Fail("no_such_folder", "There is no such folder.");
        profile.startingDirectory = dir;
    }
    const uint64_t front = ActiveTab() ? ActiveTab()->id : 0, id = nextPaneId_;
    if (split) {
        const std::string direction = op.args["direction"].asString("right");
        if (direction != "right" && direction != "down") return Fail("bad_request", "split: direction must be right or down");
        WithPaneInFront(from, true, [&] { SplitActivePane(direction == "right" ? SplitAxis::Horizontal : SplitAxis::Vertical, &profile); });
    } else if (op.args["elevated"].asBool()) {
        CreateElevatedTab(profile.elevatable, profile.elevatedTarget);
    } else {
        CreateNewTab(profile, agent::Spelled(op.args["title"].asString().substr(0, 200)));
    }
    if (!split && !op.args["focus"].asBool()) PutTabInFront(front);  // what the user types goes on where it did
    InvalidateBar();
    Tab* tab = nullptr;
    PaneSession* pane = FindPaneById(id, &tab);
    if (!pane) return Fail("failed", "It didn't open: " + renderState_.statusBanner);
    if (agents_) agents_->opened[id] = by.id;
    Outcome out;
    out.result.set("pane", Id(id));
    out.result.set("tab", Id(tab->id));
    if (!pane->isAlive()) out.result.set("message", RedactSecrets(renderState_.statusBanner));
    out.result.set("running", pane->isAlive());
    return out;
}

Outcome AppWindow::AgentClose(const Agent& by, const Op& op, const std::string& allowed) {
    const uint64_t paneId = IdOf(op.args["pane"]), tabId = IdOf(op.args["tab"]);
    if ((paneId != 0) == (tabId != 0)) return Fail("bad_request", op.name + " needs either pane or tab");
    Tab* tab = nullptr;
    PaneSession* pane = paneId ? FindPaneById(paneId, &tab) : nullptr;
    if (paneId && !pane) return NoPane(paneId);
    size_t index = tabs_.size();
    for (size_t i = 0; i < tabs_.size(); ++i)
        if (tabs_[i].get() == tab || (tabId && tabs_[i]->id == tabId)) tab = tabs_[index = i].get();
    DetachedWindow* window = nullptr;
    for (auto& win : detached_)
        if (win->tab() && (win->tab() == tab || (tabId && win->tab()->id == tabId))) tab = (window = win.get())->tab();
    if (!tab) return Fail("no_such_tab", "There is no tab " + std::to_string(tabId) + " (any more). Use list to see those there are.");
    std::vector<PaneSession*> panes;
    CollectPanes(tab->root.get(), panes);
    if (panes.size() == 1) pane = nullptr;  // the whole tab

    if (op.name == "put_back") {
        if (!window) return Fail("refused", "That tab isn't in a window of its own.");
        const uint64_t front = ActiveTab() ? ActiveTab()->id : 0;
        ReattachWindow(window, false);
        PutTabInFront(front);
        return {};
    }
    if (op.name == "pop_out") {
        if (window) return Fail("refused", "It is in a window of its own already.");
        const size_t before = detached_.size();
        const bool embedded = std::any_of(panes.begin(), panes.end(), [](PaneSession* p) { return p->embeddedWindow(); });
        const uint64_t front = ActiveTab() ? ActiveTab()->id : 0;
        WithPaneInFront((pane ? pane : tab->activePane)->id(), false, [&] {
            if (embedded) TogglePopOut();
            else if (pane) DetachActivePane();
            else DetachActiveTab();
        });
        PutTabInFront(front);
        if (!embedded && detached_.size() == before) return Fail("failed", "It didn't pop out: " + renderState_.statusBanner);
        return {};
    }

    if (window && pane) return Fail("popped_out", "One pane of a split window of its own can't be closed. Use put_back first, or close its tab.");
    if (!pane && tabs_.size() + detached_.size() == 1) return Fail("refused", "It is the last tab: closing it would close Termi-nous. Open another first.");
    // Its own sessions, and those that have ended, are an agent's to close.
    std::string names;
    for (PaneSession* p : pane ? std::vector<PaneSession*>{pane} : panes) {
        const auto opened = agents_->opened.find(p->id());
        if (!p->isAlive() || (opened != agents_->opened.end() && opened->second == by.id)) continue;
        names += std::string(names.empty() ? "" : ", ") + (p->profile().production ? "PRODUCTION session " : "") + agent::Spelled(p->DisplayTitle());
    }
    if (!names.empty())
        if (auto ask = Leave(allowed, "close:" + std::to_string(pane ? pane->id() : tab->id), "Allow Closing It", "close, with what runs there: " + names)) return *ask;
    if (window) OnDetachedWindowClosed(window);
    else if (pane) ClosePane(index, pane);
    else CloseTab(index);
    InvalidateBar();
    return {};
}

Outcome AppWindow::AgentType(const Agent& by, const Op& op, const std::string& allowed) {
    const uint64_t id = IdOf(op.args["pane"]);
    PaneSession* pane = FindPaneById(id);
    if (!pane) return NoPane(id);
    if (!pane->isAlive()) return Fail("ended", "The session in that pane has ended.");
    if (pane->embeddedWindow()) return Fail("no_text", "That pane shows another window (a remote screen or a web page), which can't be typed into.");
    SessionState state;
    SessionStateForPlugins(id, state);

    const bool run = op.name == "run";
    const std::string text = op.args[run ? "command" : "text"].asString();
    const bool enter = run || op.args["enter"].asBool();
    std::vector<KeyChord> keys;
    std::string typed = agent::Spelled(text) + (enter ? " [Enter]" : "");
    if (op.name == "keys") {
        typed.clear();
        for (size_t i = 0; i < op.args["keys"].size(); ++i) {
            const std::string key = op.args["keys"].at(i).asString();
            KeyChord chord;
            if (!ParseKeyChord(key, chord) || (chord.mods & kModWin))
                return Fail("bad_request", "There is no key \"" + agent::Spelled(key.substr(0, 40)) + "\". Keys are written ctrl+c, enter, up, pageup, f5.");
            keys.push_back(chord);
            typed += (i ? " " : "") + KeyChordToString(chord);
        }
    } else if (text.size() > agent::kMaxTyped) {
        return Fail("too_large", "At most " + std::to_string(agent::kMaxTyped) + " bytes can be typed at once.");
    } else if (text.empty() && !enter) {
        return Fail("bad_request", "There is nothing to type.");
    }
    if ((run || op.args["at_prompt"].asBool()) && state.atPrompt == 0)
        return Fail("not_at_prompt", "Something is running there, or something is typed at the prompt already: nothing was typed. Read the pane.");
    if (!run && op.args["at_prompt"].asBool() && state.atPrompt < 0)
        return Fail("not_at_prompt", "That shell doesn't mark its prompts, so whether it is at one isn't known: nothing was typed. Read the pane.");

    const bool elevated = pane->isElevated() || pane->profile().elevated != ElevatedShell::None || IsProcessElevated();
    if (pane->profile().production || elevated) {
        const std::string which = std::string(pane->profile().production ? "a PRODUCTION session" : "") + (pane->profile().production && elevated ? " that is " : "") +
                                  (elevated ? "an ADMINISTRATOR session" : "");
        if (auto ask = Leave(allowed, "type:" + std::to_string(id), "Allow All Typing Here", "type into " + which + ", " + agent::Spelled(pane->DisplayTitle()) + ":\n" + typed)) return *ask;
    }

    Seen& seen = agents_->seen[{by.id, id}];
    const std::string cursor = agent::ReadPane(pane->terminal(), "", 1).cursor;
    seen.prompts = state.prompts;
    seen.cursor = cursor;
    seen.typed = true;
    for (const KeyChord& k : keys) {
        const unsigned mods = (k.mods & kModShift ? TN_KEY_SHIFT : 0u) | (k.mods & kModCtrl ? TN_KEY_CTRL : 0u) | (k.mods & kModAlt ? TN_KEY_ALT : 0u);
        if (!SendKeyToSession(id, k.vk, mods, "")) return Fail("failed", "The key " + KeyChordToString(k) + " can't be sent to a terminal; those before it were.");
    }
    if (keys.empty() && !TypeIntoSession(id, text, enter)) return Fail("failed", "It couldn't be typed: the session has ended.");
    Outcome out;
    if (run) {
        Op then{"_run", op.args};
        then.args.set("prompts", static_cast<double>(state.prompts));
        then.args.set("cursor", cursor);
        then.args.set("until", static_cast<double>(GetTickCount64()) + std::min(op.args["timeout_ms"].asInt(agent::kDefaultWaitMs), agent::kMaxWaitMs));
        out.then = std::move(then);
    } else {
        out.result.set("cursor", cursor);
    }
    return out;
}

// One look at what is waited for; `then` has the next.
Outcome AppWindow::AgentWait(const Agent& by, const Op& op) {
    const uint64_t id = IdOf(op.args["pane"]), now = GetTickCount64();
    PaneSession* pane = FindPaneById(id);
    if (!pane) return NoPane(id);
    const Terminal& term = pane->terminal();
    SessionState state;
    SessionStateForPlugins(id, state);
    Seen& seen = agents_->seen[{by.id, id}];
    const bool run = op.name == "_run";
    const std::string what = run ? state.prompts > 0 ? "prompt" : "quiet" : op.args["for"].asString();
    Op next = op;
    if (op.name == "wait") {
        if (what != "prompt" && what != "output" && what != "text" && what != "quiet" && what != "exit")
            return Fail("bad_request", "wait: for must be prompt, output, text, quiet or exit");
        if (what == "text" && op.args["text"].asString().empty()) return Fail("bad_request", "wait: for=text needs text");
        next.name = "_wait";
        next.args.set("until", static_cast<double>(now) + std::min(op.args["timeout_ms"].asInt(agent::kDefaultWaitMs), agent::kMaxWaitMs));
        next.args.set("cursor", seen.typed ? seen.cursor : agent::ReadPane(term, "", 1).cursor);
        // After typing, the prompt after what was typed; otherwise the shell being at one, now or later.
        next.args.set("prompts", seen.typed ? Json(static_cast<double>(seen.prompts)) : Json(-1));
    }
    const double version = static_cast<double>(term.version());
    if (next.args["version"].asNumber(-1) != version) next.args.set("quiet_since", static_cast<double>(now));
    const bool changed = next.args["version"].asNumber(-1) != version;
    next.args.set("version", version);

    // A shell that has just been opened hasn't had time to.
    if (!run && what == "prompt" && state.prompts == 0 && now - static_cast<uint64_t>(next.args["quiet_since"].asNumber()) >= kNoMarksMs)
        return Fail("no_prompt_marks", "That shell doesn't mark its prompts, so waiting for one can't work. Wait for quiet or text instead.");
    const bool ended = !pane->isAlive() && !pane->HasPendingOutput();
    bool done = what == "exit" && ended;
    if (what == "prompt") done = state.prompts > next.args["prompts"].asNumber(-1) && (run || seen.typed ? state.atPrompt != 0 : state.atPrompt == 1);
    if (what == "quiet") done = now - static_cast<uint64_t>(next.args["quiet_since"].asNumber()) >= kQuietMs;
    if (what == "output") done = !agent::ReadPane(term, next.args["cursor"].asString(), 1).unchanged;
    if (what == "text" && changed)
        done = agent::ReadPane(term, next.args["cursor"].asString(), agent::kDefaultLines).text.find(op.args["text"].asString()) != std::string::npos;
    if (!done && !ended && now < static_cast<uint64_t>(next.args["until"].asNumber())) {
        Outcome out;
        out.then = std::move(next);
        return out;
    }
    if (done) seen.typed = false;
    Outcome out;
    out.result.set("done", done);
    if (!done) out.result.set(ended ? "ended" : "timed_out", true);
    if (done && what == "prompt") out.result.set("exit_code", term.lastExitCode());
    if (ended) out.result.set("ended_with", pane->exitCode());
    if (run) {
        const agent::PaneText got = agent::ReadPane(term, next.args["cursor"].asString(), op.args["max_lines"].asInt(agent::kDefaultLines));
        if (what == "quiet") out.result.set("note", "That shell doesn't mark its prompts: this is what came until it was quiet for a second, and it may not have finished.");
        out.result.set("text", got.text);
        out.result.set("cursor", got.cursor);
        if (got.omitted > 0) out.result.set("omitted_lines", static_cast<double>(got.omitted));
        seen.cursor = got.cursor;
    }
    return out;
}

Outcome AppWindow::AgentAction(const Agent&, const Op& op, const std::string& allowed) {
    std::vector<std::pair<std::string, std::string>> known;  // action, label
    const auto add = [&](const std::string& action, const std::string& label) {
        if (std::none_of(known.begin(), known.end(), [&](const auto& k) { return k.first == action; })) known.push_back({action, label});
    };
    for (const PaletteAction& a : PaletteActions()) add(a.action, a.label);
    for (const ShortcutInfo& s : ShortcutList()) add(s.action, s.label);
    if (plugins_)
        for (const auto& c : plugins_->Commands()) add(c.action(), c.label);

    Outcome out;
    if (op.name == "actions") {
        Json list = Json::MakeArray();
        for (const auto& [action, label] : known) {
            const agent::Risk risk = agent::ActionRisk(action);
            const std::string filter = op.args["filter"].asString();
            if (risk == agent::Risk::Never || !(Contains(action, filter) || Contains(label, filter))) continue;
            Json j = Json::MakeObject();
            j.set("name", action);
            j.set("label", label);
            if (agent::ActionNeedsPane(action)) j.set("needs_pane", true);
            if (risk == agent::Risk::Ask) j.set("asks_user", true);
            list.push(std::move(j));
        }
        out.result.set("actions", list);
        return out;
    }
    const std::string name = op.args["name"].asString();
    const auto at = std::find_if(known.begin(), known.end(), [&](const auto& k) { return k.first == name; });
    if (at == known.end()) return Fail("no_such_action", "There is no action by that name. Use actions to see them.");
    const agent::Risk risk = agent::ActionRisk(name);
    if (risk == agent::Risk::Never) return Fail("refused", "Agents can't do that. If it is needed, ask the user to: " + at->second);
    const uint64_t id = IdOf(op.args["pane"]);
    PaneSession* pane = FindPaneById(id);
    if (!op.args["pane"].isNull() && !pane) return NoPane(id);
    if (agent::ActionNeedsPane(name) && !pane) return Fail("needs_pane", name + " works on a pane: say which.");
    if (pane && std::any_of(detached_.begin(), detached_.end(), [&](const auto& w) { return w->OwnsPane(id); }))
        return Fail("popped_out", "That pane is in a window of its own, which actions don't reach. Use put_back first.");
    if (pane && (name == "splitRight" || name == "splitDown" || name == "duplicatePane") && (pane->profile().production || pane->profile().elevated != ElevatedShell::None))
        return Fail("refused", "Use split for that pane: the user is asked.");
    if (name == "newDefaultTab" && settings_.DefaultProfile().production) return Fail("refused", "Use open: the user is asked.");
    if (risk == agent::Risk::Ask) {
        // What is typed in a tab that types to all its panes reaches the others too.
        std::vector<PaneSession*> reached;
        if (pane) reached.push_back(pane);
        for (const auto& tab : tabs_) {
            std::vector<PaneSession*> panes;
            CollectPanes(tab->root.get(), panes);
            if (tab->broadcastInput && std::find(panes.begin(), panes.end(), pane) != panes.end()) reached = panes;
        }
        const bool production = std::any_of(reached.begin(), reached.end(), [](const PaneSession* p) { return p->profile().production; });
        const bool elevated = pane && (IsProcessElevated() || std::any_of(reached.begin(), reached.end(), [](const PaneSession* p) {
                                           return p->isElevated() || p->profile().elevated != ElevatedShell::None;
                                       }));
        std::string where = !pane ? "" : std::string(" in the ") + (production ? "PRODUCTION " : "") + (elevated ? "ADMINISTRATOR " : "") + "session " + agent::Spelled(pane->DisplayTitle());
        if (reached.size() > 1) where += ", whose tab types to all " + std::to_string(reached.size()) + " of its sessions";
        if (auto ask = Leave(allowed, "action:" + name + ":" + std::to_string(id) + (reached.size() > 1 ? ":all" : ""), "Allow This Action", "choose \"" + agent::Spelled(at->second) + "\"" + where)) return *ask;
    }
    const std::string before = renderState_.statusBanner;
    renderState_.statusBanner.clear();
    const bool moves = name.rfind("focus", 0) == 0 || name == "nextTab" || name == "prevTab" || name == "newTab" || name == "newDefaultTab";
    if (pane) WithPaneInFront(id, !moves, [&] { ExecuteAction(name); });
    else ExecuteAction(name);
    if (renderState_.statusBanner.empty()) renderState_.statusBanner = before;
    else out.result.set("message", RedactSecrets(renderState_.statusBanner));
    if (renderState_.overlay != OverlayMode::None) out.result.set("note", "It opened a list or box in the panel for the user to go on with; you can't.");
    return out;
}

Outcome AppWindow::AgentSettings(const Op& op, const std::string& allowed) {
    Outcome out;
    const std::string key = op.args["key"].asString();
    const auto reloaded = [&] {
        ExecuteAction("reloadSettings");
        if (!settings_.warnings.empty()) out.result.set("warnings", List(settings_.warnings));
        return out;
    };
    if (op.name == "reload") return reloaded();
    if (op.name == "settings") {
        const Json root = ReadSettingsRoot();
        if (!root.isObject()) return Fail("failed", "settings.json can't be read.");
        if (!op.args["key"].isNull()) {
            if (!root.has(key)) out.result.set("is_default", true);
            // As the value of its key, so that one whose own name says it is a secret is masked too.
            Json one = Json::MakeObject();
            one.set(key, root[key]);
            out.result.set("value", agent::WithoutSecrets(one)[key]);
            return out;
        }
        Json brief = Json::MakeObject(), larger = Json::MakeArray();
        const Json shown = agent::WithoutSecrets(root);
        for (size_t i = 0; i < shown.objectSize(); ++i) {
            if (shown.valueAt(i).Dump(-1).size() <= 1000) brief.set(shown.keyAt(i), shown.valueAt(i));
            else larger.push(shown.keyAt(i));
        }
        out.result.set("settings", brief);
        out.result.set("larger", larger);
        return out;
    }

    if (key.empty() || key.size() > 64 || !std::all_of(key.begin(), key.end(), [](unsigned char c) { return c < 0x80 && isalnum(c); }))
        return Fail("bad_request", "set: key is the name of a setting at the top of settings.json");
    const agent::Risk risk = agent::SettingRisk(key);
    if (risk == agent::Risk::Never)
        return Fail("refused", key == "hostLookup" ? "Hosts are changed with save_host and remove_host." : "Agents can't change that setting. The user can: AI Agent Access in the command palette.");
    const Json& value = op.args["value"];
    const std::string text = value.Dump(2);
    if (text.find(agent::kMasked) != std::string::npos)
        return Fail("refused", "The value has " + std::string(agent::kMasked) + " in it, which stands for something you weren't shown and would be lost. The user must change this one.");
    const Json before = ReadSettingsValue(key);
    if (!agent::KeepsProductionMarks(before, value)) return Fail("refused", "That would take away a production mark, or rename what has it, which only the user can.");
    if (risk == agent::Risk::Ask)
        if (auto ask = Leave(allowed, "set:" + key, "Allow Any Value", "change the setting " + key + " to:\n" + agent::Spelled(text))) return *ask;
    std::string error;
    if (!UpdateSettingsFile({{key, value}}, &error)) return Fail("failed", "The setting couldn't be saved: " + error);
    return reloaded();
}

Outcome AppWindow::AgentHosts(const Op& op, const std::string& allowed) {
    const std::vector<HostRecord> hosts = AllHosts(ReadSettingsRoot());
    const auto described = [](const HostRecord& h) {
        Json j = Json::MakeObject();
        j.set("name", h.name);
        j.set("host", h.host);
        if (!h.type.empty()) j.set("type", h.type);
        if (!h.mac.empty()) j.set("mac", h.mac);
        if (!h.timezone.empty()) j.set("timezone", h.timezone);
        j.set("production", h.production);
        Json ports = Json::MakeObject();
        for (const auto& [port, name] : h.portNames) ports.set(std::to_string(port), name);
        if (ports.objectSize()) j.set("port_names", ports);
        j.set("seen_by", List({h.seenBy.begin(), h.seenBy.end()}));
        return j;
    };
    Outcome out;
    if (op.name == "hosts") {
        Json list = Json::MakeArray();
        const std::string filter = op.args["filter"].asString();
        for (const HostRecord& h : hosts) {
            if (!Contains(h.name, filter) && !Contains(h.host, filter) && !Contains(h.type, filter)) continue;
            Json j = described(h);
            Json uses = Json::MakeArray();
            for (const HostUse& u : h.uses) {
                Json use = Json::MakeObject();
                use.set("plugin", u.plugin);
                use.set("name", u.name);
                if (u.port) use.set("port", u.port);
                uses.push(std::move(use));
            }
            j.set("uses", uses);
            list.push(std::move(j));
        }
        out.result.set("hosts", list);
        return out;
    }
    if (!plugins_) return Fail("failed", "Plugins aren't loaded.");
    const std::string name = op.args["name"].asString();
    const auto at = std::find_if(hosts.begin(), hosts.end(), [&](const HostRecord& h) { return h.name == name; });
    if (!name.empty() && at == hosts.end()) return Fail("no_such_host", "There is no host by that name. Use hosts to see them.");
    const HostRecord* before = at == hosts.end() ? nullptr : &*at;
    std::string error;
    if (op.name == "remove_host") {
        if (!before) return Fail("bad_request", "remove_host needs a name");
        if (auto ask = Leave(allowed, "remove-host", "Allow All Removals", std::string("remove the ") + (before->production ? "PRODUCTION " : "") + "host " + agent::Spelled(name) + " from every plugin:\n" +
                                          agent::Spelled(described(*before).Dump(2)))) return *ask;
        return plugins_->SaveHostRecord(before, nullptr, error) ? out : Fail("failed", error);
    }

    HostRecord after = before ? *before : HostRecord{};
    if (!before) after.type = "unknown";
    const Json& set = op.args["set"];
    for (size_t i = 0; i < set.objectSize(); ++i) {
        const std::string& field = set.keyAt(i);
        const Json& v = set.valueAt(i);
        bool good = v.isString();
        if (field == "name") after.name = v.asString();
        else if (field == "host") after.host = v.asString();
        else if (field == "timezone") after.timezone = v.asString();
        else if (field == "mac") after.mac = v.asString();
        else if (field == "type") {
            after.type = v.asString();
            good = std::any_of(HostTypes().begin(), HostTypes().end(), [&](const HostType& t) { return after.type == t.id; });
        } else if (field == "production") {
            good = v.isBool();
            after.production = v.asBool();
            after.productionDiffers = false;
        } else if (field == "port_names") {
            good = v.isObject();
            after.portNames.clear();
            for (size_t k = 0; good && k < v.objectSize(); ++k) {
                const std::string& port = v.keyAt(k);
                good = v.valueAt(k).isString() && !port.empty() && port.size() <= 5 && port.find_first_not_of("0123456789") == std::string::npos &&
                       std::stoi(port) >= 1 && std::stoi(port) <= 65535;
                if (good) after.portNames[std::stoi(port)] = v.valueAt(k).asString();
            }
        } else if (field == "seen_by") {
            good = v.isArray();
            after.seenBy.clear();
            for (size_t k = 0; good && k < v.size(); ++k) {
                const std::string plugin = v.at(k).asString();
                good = plugin == kMapPlugin || std::find(HostPlugins().begin(), HostPlugins().end(), plugin) != HostPlugins().end();
                after.seenBy.insert(plugin);
            }
        } else {
            return Fail("bad_request", "save_host: set can have name, host, type, mac, timezone, production, port_names and seen_by");
        }
        if (!good) return Fail("bad_request", "save_host: " + field + " isn't as it should be; the guide says how each is written.");
    }
    if (before && (before->production || before->productionDiffers) && !after.production)
        return Fail("refused", "Only the user can take away a production mark, in All Hosts.");
    if (auto ask = Leave(allowed, "save-host", "Allow All Host Edits", before ? "change the host " + agent::Spelled(name) + " from the first to the second:\n" + agent::Spelled(described(*before).Dump(2) + "\n\n" + described(after).Dump(2))
                                                      : "add a host:\n" + agent::Spelled(described(after).Dump(2)))) return *ask;
    return plugins_->SaveHostRecord(before, &after, error) ? out : Fail("failed", error);
}

Outcome AppWindow::AgentPlugins(const Op& op, const std::string& allowed) {
    if (!plugins_) return Fail("failed", "Plugins aren't loaded.");
    std::vector<PluginManager::MenuItem> items;
    for (const auto& section : plugins_->Sections())
        for (auto& i : plugins_->SectionMenu(section.name))
            if (std::none_of(items.begin(), items.end(), [&](const auto& o) { return o.pluginId == i.pluginId && o.id == i.id; })) items.push_back(std::move(i));
    Outcome out;
    if (op.name == "plugins") {
        Json list = Json::MakeArray();
        for (const auto& p : plugins_->plugins()) {
            Json j = Json::MakeObject();
            j.set("id", p.id);
            j.set("name", p.name);
            j.set("loaded", p.loaded);
            Json commands = Json::MakeArray(), menu = Json::MakeArray();
            if (p.id != "vault") {  // see ActionRisk
                for (const auto& c : plugins_->Commands())
                    if (c.pluginId == p.id) commands.push(c.action());
                for (const auto& i : items) {
                    if (i.pluginId != p.id) continue;
                    Json row = Json::MakeObject();
                    row.set("item", i.id);
                    row.set("label", i.label);
                    menu.push(std::move(row));
                }
            }
            if (commands.size()) j.set("actions", commands);
            if (menu.size()) j.set("menu", menu);
            list.push(std::move(j));
        }
        out.result.set("plugins", list);
        return out;
    }
    const std::string plugin = op.args["plugin"].asString(), item = op.args["item"].asString();
    if (plugin == "vault") return Fail("refused", "Agents can't use the password managers.");
    const auto at = std::find_if(items.begin(), items.end(), [&](const auto& i) { return i.pluginId == plugin && i.id == item; });
    if (at == items.end()) return Fail("no_such_item", "There is no such plugin or row in its menu. Use plugins to see them.");
    if (auto ask = Leave(allowed, "menu:" + plugin + ":" + item, "Allow This Choice", "choose \"" + agent::Spelled(at->label) + "\" in the menu of the " + plugin + " plugin")) return *ask;
    plugins_->MenuItemChosen(plugin, item);
    return out;
}

}  // namespace tn
