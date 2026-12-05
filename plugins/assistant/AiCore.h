// The AI assistant's parts that don't need a window or the network: masking secrets in text sent to a provider, the
// requests for Anthropic's Messages API and Google's Gemini API, reading their streamed answers (server-sent events),
// and their lists of models.
#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "Json.h"

namespace tn::ai {

// --- Secrets

// The text with what looks like a secret replaced by [REDACTED]: private key blocks, API keys and tokens with known
// forms (Anthropic, OpenAI, GitHub, GitLab, AWS, Google, Slack, Stripe, JSON web tokens), Authorization headers,
// passwords in URLs, and the values of settings named like password, secret, token or key. `count` gets how many.
std::string RedactSecrets(const std::string& text, int* count = nullptr);

// --- Commands

// Why a command could do harm (deleting, overwriting, formatting, forcing, shutting down...), or nothing.
std::string RiskyCommand(const std::string& command);
// The command in an answer: its last code block, when that is one line; empty otherwise.
std::string CommandFromAnswer(const std::string& answer);

// --- Conversations

enum class Provider { Anthropic, Gemini };

struct Turn {
    bool user = true;
    std::string text;  // what was said (for an answer, its text)
    Json content;      // an answer's content as the provider sent it, sent back as it was; null for the user's turns
};

struct Request {
    Provider provider = Provider::Anthropic;
    std::string model;
    std::string system;
    std::vector<Turn> turns;
    int maxTokens = 32000;
    std::string effort;      // Anthropic: low, medium, high...; empty leaves it to the model
    Json schema;             // a JSON schema the answer must follow; null for free text
};

// The request's body, and the URL path (after the host) it goes to.
std::string RequestBody(const Request& r);
std::string RequestPath(const Request& r);
// The request's headers, CRLF after each, with the API key: Anthropic's version, and the beta that the fallbacks need.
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
};

// Reads one provider's events into an Answer. `delta` gets the text each event added.
class StreamReader {
public:
    explicit StreamReader(Provider p);
    void Event(const SseParser::Event& e, std::string* delta = nullptr);
    Answer& answer() { return answer_; }
    void Finish();  // puts the content together, once the stream has ended

private:
    struct Block {
        Json start;
        std::string text, thinking, signature, json;
    };
    Provider provider_;
    Answer answer_;
    std::vector<Block> blocks_;
    std::string signature_;  // Gemini: the last thought signature, sent back with the text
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
std::string ModelsPath(Provider p);
// The model to start with when none is chosen: Anthropic's default, or Google's current Flash (or else Pro) in the list.
std::string DefaultModel(Provider p, const std::vector<Model>& available);

}  // namespace tn::ai
