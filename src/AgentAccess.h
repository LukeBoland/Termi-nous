// AI agents controlling Termi-nous: what they may ask (a checked request of one or more operations), how one is let in
// (a code the user reads in Termi-nous and gives to it), what it must have the user's leave for, and the answers.
//
// No windows or pipes here, so that all of it is tested on its own: AgentPipe.h carries requests and answers,
// AgentHost.cpp does the operations in the program's window, and AgentClient.cpp is the command agents run.
// docs/agent-guide.md is what agents are told; a test checks that it has every operation and parameter below.
//
// A request: {"token": "...", "keep_going": false, "ops": [{"op": "type", "pane": 3, "text": "ls"}, ...]}
// Its answer: {"ok": true, "results": [{"op": "type", "ok": true, ...}]}, an operation that failed having
// "ok": false, "error" (a fixed word) and "message". The operations after it aren't done, unless "keep_going".
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "Json.h"
#include "Terminal.h"

namespace tn::agent {

inline constexpr size_t kMaxRequest = 1 << 20;     // bytes
inline constexpr size_t kMaxAnswer = 2 << 20;
inline constexpr size_t kMaxOps = 64;
inline constexpr size_t kMaxTyped = 64 * 1024;
inline constexpr size_t kMaxRead = 256 * 1024;     // of one operation's text
inline constexpr int kDefaultLines = 200, kMaxLines = 5000;
inline constexpr int kDefaultWaitMs = 30 * 1000, kMaxWaitMs = 10 * 60 * 1000;

// --- Requests

struct Param {
    const char* name;
    char type;      // 's' text, 'n' whole number, 'b' true or false, 'l' list of text, 'o' object, 'j' any value
    bool required;
};
struct OpSpec {
    const char* name;
    std::vector<Param> params;
};
const std::vector<OpSpec>& Ops();

struct Op {
    std::string name;
    Json args;  // checked: only its parameters, each of its type
};
struct Request {
    std::string token;
    bool keepGoing = false;
    std::vector<Op> ops;
};
// False with why. Numbers and true or false may come as text ("3"), as from a command line.
bool ParseRequest(const std::string& text, Request& out, std::string& error);

// --- Letting agents in

struct Agent {
    uint64_t id = 0;
    std::string name;
};

// Pairing codes and the agents let in, kept in memory only. For any thread.
class Access {
public:
    static constexpr uint64_t kCodeMs = 2 * 60 * 1000;         // how long a code can be used
    static constexpr int kTries = 3;                           // wrong codes, after which it can't be
    static constexpr uint64_t kPauseMs = 30 * 1000;            // before another can be asked for, after one failed
    static constexpr uint64_t kIdleMs = 60 * 60 * 1000;        // an agent not heard from is let go
    static constexpr uint64_t kLongestMs = 12 * 60 * 60 * 1000;
    static constexpr size_t kMostAgents = 4;

    // `random` fills a buffer from a cryptographic generator; false if it couldn't.
    explicit Access(std::function<bool(void*, size_t)> random) : random_(std::move(random)) {}

    // A new code for an agent: its request's id, with the code to show the user (and nobody else). Empty with why.
    std::string Ask(const std::string& name, uint64_t now, std::string& code, std::string& error, std::string& message);
    // The code as the user gave it to the agent: a token, or empty with why. `ended`: the code is no longer of use.
    std::string Enter(const std::string& request, const std::string& code, uint64_t now, bool& ended, std::string& error,
                      std::string& message);
    // The user closed the code's window, or it went out of date.
    void EndRequest(const std::string& request, uint64_t now);

    // The agent with that token, which has now been heard from; none if it isn't let in (any more).
    std::optional<Agent> Find(const std::string& token, uint64_t now);
    bool IsIn(uint64_t id, uint64_t now);
    std::vector<Agent> Agents(uint64_t now);
    void Remove(uint64_t id);
    void RemoveAll();  // the code waiting too

    // What the user has allowed an agent until it goes, by Question::key.
    void Allow(uint64_t id, const std::string& key);
    bool IsAllowed(uint64_t id, const std::string& key);

private:
    struct In {
        Agent agent;
        std::string token;
        uint64_t since = 0, heard = 0;
        std::set<std::string> allowed;
    };
    void Expire(uint64_t now);

    std::function<bool(void*, size_t)> random_;
    std::mutex mutex_;
    std::string request_, code_, name_;  // the one waiting
    uint64_t asked_ = 0, notBefore_ = 0, nextId_ = 1;
    int wrong_ = 0;
    std::vector<In> in_;
};

// --- What needs the user's leave

struct Question {
    std::string key;   // the same for the same kind of thing: allowing it "until it disconnects" allows these
    std::string text;  // what is asked, whole
    std::string always;  // the button that allows them all, such as "Allow All Typing Here"; "Until It Disconnects" is added
};

enum class Risk { Free, Ask, Never };
// An action of the command palette or a shortcut. One not known here, such as a plugin's, is asked about.
Risk ActionRisk(const std::string& action);
bool ActionNeedsPane(const std::string& action);  // it does something to the pane in front
// A top-level key of settings.json, to be changed.
Risk SettingRisk(const std::string& key);
// Whether everything with "production": true in one value has it in the other too, by its name (or host).
bool KeepsProductionMarks(const Json& before, const Json& after);

// Settings as shown to agents: values of keys that name a secret, and of environment variables, are masked.
Json WithoutSecrets(const Json& value);
inline constexpr const char* kMasked = "[REDACTED]";

// Text to show in a question as it really is: control characters, and invisible or direction-changing ones that could
// make it look like something else, are spelled out (<U+202E>), and ends of lines marked.
std::string Spelled(const std::string& text);

// --- Reading a pane

struct PaneText {
    std::string text;       // with \n between lines; what looks like a secret replaced
    std::string cursor;     // to give as `since` next time
    bool unchanged = false; // nothing new since `since`
    bool whole = false;     // `since` couldn't be used (none given, another width, the screen cleared): all afresh
    int64_t omitted = 0;    // lines left out before the text, for `maxLines` or its size
};
// What came after `since` (a cursor), its last line again as it is now; or the last lines without one. A full-screen
// program's screen is always given whole. `screenOnly`: just what is on the screen.
PaneText ReadPane(const Terminal& term, const std::string& since, int maxLines, bool screenOnly = false);

// --- Doing a request

// What doing an operation led to: its result, or an error, or a question for the user, or what to do next.
struct Outcome {
    Json result = Json::MakeObject();
    std::string error, message;
    std::optional<Question> question;  // nothing has been done: do it again once this is allowed
    std::optional<Op> then;            // not finished: do this in a moment, for its result
};
inline Outcome Fail(const std::string& error, const std::string& message) {
    Outcome o;
    o.error = error;
    o.message = message;
    return o;
}

struct Hooks {
    // Does one operation in the program. `allowed`: the text of the question the user has just said yes to, or "".
    std::function<Outcome(const Agent&, const Op&, const std::string& allowed)> run;
    // Asks the user: 0 no (or no answer), 1 yes, 2 yes, and until the agent goes.
    std::function<int(const Agent&, const Question&)> ask;
    // Shows the user a code, in a way no program can read; false with why. HideCode takes it away.
    std::function<bool(const std::string& request, const std::string& name, const std::string& code, std::string& why)> showCode;
    std::function<void(const std::string& request)> hideCode;
    std::function<void()> agentsChanged;
    std::function<uint64_t()> now;   // milliseconds
    std::function<bool()> pause;     // a moment between looks at something unfinished; false when it is all to end
};
// Never throws.
std::string Serve(const std::string& request, Access& access, const Hooks& hooks) noexcept;

}  // namespace tn::agent
