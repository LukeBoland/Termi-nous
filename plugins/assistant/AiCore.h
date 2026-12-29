// The AI assistant's parts that don't need a window or the network: masking secrets in text sent to a provider, the
// requests for Anthropic's Messages API, Google's Gemini API and local models (Ollama, LM Studio, Foundry Local,
// llama.cpp and other servers that speak OpenAI's chat completions API), reading their streamed answers (server-sent
// events), and their lists of models.
#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "Json.h"
#include "Secrets.h"

namespace tn::ai {

// --- Secrets

// Masking secrets in what is sent: Secrets.h, shared with saving sessions to files.
using tn::RedactSecrets;

// --- Commands

// Why a command could do harm (deleting, overwriting, formatting, forcing, shutting down...), or nothing.
std::string RiskyCommand(const std::string& command);
// Whether a command does nothing but look at things, so that it can run without asking once the user has said so. Only
// known commands in their plainest form: a list of what is harmful can always be got round.
bool OnlyLooks(const std::string& command);
// The command in an answer: its last code block, when that is one line; empty otherwise.
std::string CommandFromAnswer(const std::string& answer);
// Whether `command` would type exactly what it shows: no control characters (ESC, DEL, C1) and none of the invisible
// ones that change how text is shown (bidirectional marks, zero-width spaces).
bool PlainCommand(const std::string& command);

// --- Keys the assistant presses (send_keys)

// Text typed as keystrokes, or a key: a Windows virtual-key code and TN_KEY_* modifiers (1 Shift, 2 Ctrl, 4 Alt).
struct KeyPress {
    std::string text;
    unsigned vk = 0, mods = 0;
};
constexpr size_t kMaxKeyPresses = 50, kMaxKeysText = 2000;
// A key's name, such as "Enter", "Esc", "Up", "PageDown", "F5", "Ctrl+C", "Shift+Tab" or "Alt+X" (any case; "^C" for
// Ctrl+C). False if it isn't one: a lone character with no modifier is typed text, and Ctrl goes only with a letter
// or Space.
bool ParseKeyName(const std::string& name, KeyPress& out);
// send_keys' "keys": a list of {"text": "..."} (one line of plain text) and {"key": "<name>"}. False with why.
bool ParseKeys(const Json& keys, std::vector<KeyPress>& out, std::string& error);
// How they are shown to the user: "ls -la" [Enter] [Ctrl+C].
std::string KeysShown(const std::vector<KeyPress>& keys);
// The text they type, for RiskyCommand.
std::string KeysTyped(const std::vector<KeyPress>& keys);

// --- Conversations

enum class Provider { Anthropic, Gemini, Local };

// --- Servers

// Where requests go: Anthropic's or Google's server, or a local one.
struct Server {
    std::string host;
    int port = 443;
    bool secure = true;
    std::string base;  // the path in front of /v1/..., without a slash at the end ("" for most)
};

// A local server's address as typed: "http://127.0.0.1:11434", "localhost:1234", "https://box.lan/ollama/v1" or
// "[::1]:11434". Without http:// or https://, http. A /v1 at the end is left out (each request adds it), and so is a
// whole endpoint pasted in (/v1/chat/completions, /v1/models). false with why if it can't be one.
bool ParseServer(const std::string& text, Server& out, std::string* error = nullptr);
// The address as it is shown: "http://127.0.0.1:11434".
std::string ServerText(const Server& s);
// The provider's own server; for a local model, the one in `local` (or Ollama's, if that is empty or unusable).
Server ServerFor(Provider p, const std::string& local);
// Where Ollama and LM Studio listen unless told otherwise, then Foundry Local as tools/foundry_local_server.py starts
// it, then llama.cpp's llama-server, in the order they are tried.
std::vector<std::string> LocalServers();
// A reply to /v1/models that is a list of models ({"data": [...]}, even an empty one): what a model server says, not
// another web server on its port.
bool IsModelList(const std::string& body);
// localhost, an IPv4 address 127.x.x.x (also written ::ffff:127.x.x.x) or ::1. Not names such as 127.example.com.
bool IsLoopback(const std::string& host);

// --- Tools

// A tool the model may call, such as running a command in a session the user has granted.
struct Tool {
    std::string name;
    std::string description;
    Json schema;  // a JSON schema for its input: an object with string properties
};
// A call the model made: `id` matches the result to it (made up when the provider gives none).
struct ToolCall {
    std::string id;
    std::string name;
    Json input;
};
// What a call came to, sent back in the next user turn.
struct ToolResult {
    std::string id;
    std::string name;
    std::string content;
    bool error = false;
};

struct Turn {
    bool user = true;
    std::string text;  // what was said (for an answer, its text)
    Json content;      // an answer's content as the provider sent it, sent back as it was; null for the user's turns
    std::vector<ToolResult> results;  // a user turn: what the calls of the answer before came to (sent before the text)
    std::vector<ToolCall> calls;      // an answer: the tools it called (a local model's go back from here)
};

struct Request {
    Provider provider = Provider::Anthropic;
    std::string model;
    std::string system;
    std::vector<Turn> turns;
    int maxTokens = 32000;   // local models: sent only when smaller (the server's own limit otherwise)
    std::string effort;      // Anthropic: low, medium, high...; empty leaves it to the model
    Json schema;             // a JSON schema the answer must follow; null for free text
    std::string base;        // a local server's path in front of /v1 (Server::base)
    std::vector<Tool> tools; // tools the model may call
};

// The request's body, and the URL path (after the host) it goes to.
std::string RequestBody(const Request& r);
std::string RequestPath(const Request& r);
// The request's headers, CRLF after each, with the API key: Anthropic's version, and the beta that the fallbacks need.
// A local server needs no key; one given goes as a bearer token (LM Studio's, or a server behind a proxy).
std::string RequestHeaders(const Request& r, const std::string& key);
std::string ModelsHeaders(Provider p, const std::string& key);
const char* Host(Provider p);

// Whether Anthropic's model takes `effort` and the server-side fallbacks on refusals.
bool AnthropicTakesEffort(const std::string& model);
bool AnthropicTakesFallbacks(const std::string& model);

// --- Streamed answers

// Server-sent events, from bytes as they arrive.
class SseParser {
public:
    struct Event {
        std::string name;  // "event:" (empty if none)
        std::string data;  // the "data:" lines, joined with \n
    };
    // Adds bytes; complete events are appended to `out`.
    void Feed(const char* data, size_t size, std::vector<Event>& out);

private:
    std::string line_;
    Event current_;
    bool hasData_ = false;
};

// What a stream has said so far.
struct Answer {
    std::string text;         // the answer's text
    Json content;             // Anthropic: the content blocks; Gemini: the parts (for sending back)
    std::string model;        // the model that answered (Anthropic names it; it can be a fallback)
    std::string stopReason;   // end_turn, max_tokens, refusal...; Gemini: STOP, MAX_TOKENS, SAFETY...
    std::string refusalCategory;
    bool fellBack = false;    // a fallback model took over after a refusal
    bool done = false;
    std::string error;        // what went wrong, as the provider put it
    int inputTokens = 0, outputTokens = 0;
    std::vector<ToolCall> toolCalls;  // the tools it called, to be answered with results
};

// Reads one provider's events into an Answer. `delta` gets the text each event added.
class StreamReader {
public:
    explicit StreamReader(Provider p);
    void Event(const SseParser::Event& e, std::string* delta = nullptr);
    Answer& answer() { return answer_; }
    // Puts the content together, once the stream has ended. `delta` gets any text held back until then.
    void Finish(std::string* delta = nullptr);

private:
    struct Block {
        Json start;
        std::string text, thinking, signature, json;
    };
    Provider provider_;
    Answer answer_;
    std::vector<Block> blocks_;
    std::string signature_;  // Gemini: the last thought signature, sent back with the text
    Json geminiCalls_ = Json::MakeArray();  // Gemini: the functionCall parts, as they came (with their signatures)
    // Local: tool calls as they stream in, by index: their pieces of arguments joined.
    struct LocalCall {
        std::string id, name, arguments;
        Json object;  // arguments sent as an object rather than text (some servers)
    };
    std::vector<LocalCall> localCalls_;
    // Local: a model that writes its reasoning into the answer between <think> and </think> has that left out.
    // AfterClose: the blank lines after </think> are left out too, even when they come in chunks of their own.
    enum class Think { Undecided, Inside, AfterClose, Outside } think_ = Think::Undecided;
    std::string thinkBuffer_;
    void LocalText(const std::string& text, std::string* delta);
};

// An error body (not a stream) turned into words.
std::string ErrorText(Provider p, int status, const std::string& body);

// --- Models

struct Model {
    std::string id;
    std::string name;
};
// The models a provider's list endpoint returned that can hold a conversation.
std::vector<Model> ParseModels(Provider p, const std::string& body);
// `base`: a local server's path in front of /v1.
std::string ModelsPath(Provider p, const std::string& base = std::string());
// The model to start with when none is chosen: Anthropic's default, Google's current Flash (or else Pro) in the list,
// or the first one a local server has. `preferred`, if it is in the list, comes before all of these: the model a local
// server says it is serving (Foundry Local's lists its whole catalog, though only the loaded model answers).
std::string DefaultModel(Provider p, const std::vector<Model>& available, const std::string& preferred = std::string());
// What tools/foundry_local_server.py writes while it serves ({"url": ..., "model": ...}): the model, if it is serving
// at `server`'s address, else "".
std::string ServedModel(const std::string& stateJson, const Server& server);

}  // namespace tn::ai
