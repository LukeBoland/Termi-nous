#include "AiCore.h"

#include <algorithm>
#include <cstdlib>
#include <regex>

namespace tn::ai {

namespace {

// Replaces each match: `keep` is the number of the group kept in front of [REDACTED] (0 for none).
std::string Replace(const std::string& text, const std::regex& re, int keep, const char* with, int& count) {
    std::string out;
    out.reserve(text.size());
    auto begin = std::sregex_iterator(text.begin(), text.end(), re);
    size_t last = 0;
    for (auto it = begin; it != std::sregex_iterator(); ++it) {
        const std::smatch& m = *it;
        out.append(text, last, static_cast<size_t>(m.position(0)) - last);
        if (keep > 0) out += m.str(keep);
        out += with;
        last = static_cast<size_t>(m.position(0) + m.length(0));
        ++count;
    }
    out.append(text, last, std::string::npos);
    return out;
}

bool StartsWith(const std::string& s, const char* prefix) { return s.rfind(prefix, 0) == 0; }

// An answer's content blocks as they go back: after a fallback part-way through, the thinking and tool calls of the
// model that declined are left out (the fallback block stays where it was); empty text blocks are left out.
Json EchoContent(const Json& content) {
    size_t lastFallback = std::string::npos;
    for (size_t i = 0; i < content.size(); ++i)
        if (content.at(i)["type"].asString() == "fallback") lastFallback = i;
    Json out = Json::MakeArray();
    for (size_t i = 0; i < content.size(); ++i) {
        const Json& b = content.at(i);
        const std::string type = b["type"].asString();
        if (lastFallback != std::string::npos && i < lastFallback &&
            (type == "thinking" || type == "redacted_thinking" || type == "tool_use" || type == "server_tool_use"))
            continue;
        if (type == "text" && b["text"].asString().empty()) continue;
        out.push(b);
    }
    return out;
}

}  // namespace

std::string RedactSecrets(const std::string& text, int* count) {
    using std::regex;
    constexpr auto ecma = regex::ECMAScript, icase = regex::ECMAScript | regex::icase;
    static const regex privateKey(R"(-----BEGIN [A-Z0-9 ]*PRIVATE KEY-----[\s\S]*?(-----END [A-Z0-9 ]*PRIVATE KEY-----|$))", ecma);
    static const regex tokens(
        R"(\b(sk-ant-[A-Za-z0-9_\-]{16,}|sk-(proj-)?[A-Za-z0-9_\-]{20,}|gh[pousr]_[A-Za-z0-9]{30,}|github_pat_[A-Za-z0-9_]{30,})"
        R"(|glpat-[A-Za-z0-9_\-]{20,}|(AKIA|ASIA)[0-9A-Z]{16}|AIza[0-9A-Za-z_\-]{35}|xox[abprs]-[A-Za-z0-9\-]{10,})"
        R"(|(sk|rk)_(live|test)_[A-Za-z0-9]{16,}|eyJ[A-Za-z0-9_\-]{8,}\.eyJ[A-Za-z0-9_\-]{8,}\.[A-Za-z0-9_\-]{8,}))",
        ecma);
    static const regex authorization(R"(((?:authorization|proxy-authorization)\s*[:=]\s*(?:bearer|basic|token|digest)?\s*)[^\s"',;]+)", icase);
    static const regex bearer(R"((\bbearer\s+)[A-Za-z0-9._~+/=\-]{12,})", icase);
    static const regex urlPassword(R"(([a-z][a-z0-9+.\-]*://[^\s:/@]+:)[^\s@/]+@)", icase);
    static const regex option(R"((--?(?:password|passwd|pass|token|secret|api-?key|access-?key|client-?secret)(?:=|\s+))(?!\[REDACTED\])("[^"\n]*"|'[^'\n]*'|[^\s"']+))", icase);
    static const regex setting(
        R"(([\w.\-]*(?:password|passwd|pwd|secret|token|api[_\-]?key|apikey|access[_\-]?key|private[_\-]?key|credential)s?[\w.\-]*["']?\s*[:=]\s*)(?!\[REDACTED\])("[^"\n]*"|'[^'\n]*'|[^\s;,"'<>]+))",
        icase);
    int n = 0;
    std::string out = Replace(text, privateKey, 0, "[REDACTED PRIVATE KEY]", n);
    out = Replace(out, tokens, 0, "[REDACTED]", n);
    out = Replace(out, authorization, 1, "[REDACTED]", n);
    out = Replace(out, bearer, 1, "[REDACTED]", n);
    out = Replace(out, urlPassword, 1, "[REDACTED]@", n);
    out = Replace(out, option, 1, "[REDACTED]", n);
    out = Replace(out, setting, 1, "[REDACTED]", n);
    if (count) *count = n;
    return out;
}

std::string RiskyCommand(const std::string& command) {
    using std::regex;
    static const struct {
        regex pattern;
        const char* why;
    } kRisks[] = {
        {regex(R"((^|[\s;&|(])(rm|rmdir)\s+(-[a-z]*[rf]|--recursive|--force))", regex::icase), "It deletes files, recursively or forced."},
        {regex(R"((^|[\s;&|(])(del|erase)\s.*(/s|/q))", regex::icase), "It deletes files."},
        {regex(R"((^|[\s;&|(])(rd|rmdir)\s.*/s)", regex::icase), "It deletes a folder and everything in it."},
        {regex(R"(remove-item\b.*-(recurse|force))", regex::icase), "It deletes files, recursively or forced."},
        {regex(R"((^|[\s;&|(])(format|mkfs(\.\w+)?|diskpart|fdisk|parted|wipefs)\b)", regex::icase), "It formats or partitions a disk."},
        {regex(R"((^|[\s;&|(])dd\s.*\bof=)", regex::icase), "It writes straight to a file or device."},
        {regex(R"((^|[\s;&|(])(shutdown|reboot|halt|poweroff)\b|stop-computer|restart-computer)", regex::icase), "It shuts down or restarts the computer."},
        {regex(R"(git\s+(reset\s+--hard|clean\s+-[a-z]*f|push\s+.*(--force|-f\b)|checkout\s+--\s|branch\s+-D))", regex::icase), "It throws away Git work or rewrites what others have."},
        {regex(R"(\b(drop|truncate)\s+(table|database|schema)\b)", regex::icase), "It deletes database tables or data."},
        {regex(R"((^|[\s;&|(])(chmod|chown|icacls|takeown)\s.*(-R|/t|/r)\b)", regex::icase), "It changes permissions on many files at once."},
        {regex(R"((curl|wget|iwr|invoke-webrequest|irm|invoke-restmethod)\b.*\|\s*(sh|bash|iex|invoke-expression|python|pwsh|powershell))", regex::icase), "It runs a script downloaded from the internet."},
        {regex(R"((^|[\s;&|(])(kill|pkill|killall|taskkill|stop-process)\b)", regex::icase), "It ends running programs."},
        {regex(R"((^|[^>])>\s*[^\s&|>])"), "It overwrites a file with >."},
        {regex(R"((^|[\s;&|(])(sudo|runas)\b)", regex::icase), "It runs as an administrator."},
        {regex(R"(reg(\.exe)?\s+(delete|add)\b|remove-itemproperty|set-itemproperty\s+.*hk(lm|cu))", regex::icase), "It changes the Windows registry."},
    };
    for (const auto& r : kRisks)
        if (std::regex_search(command, r.pattern)) return r.why;
    return {};
}

std::string CommandFromAnswer(const std::string& answer) {
    // The last ``` fence pair.
    const size_t close = answer.rfind("```");
    if (close == std::string::npos || close == 0) return {};
    const size_t open = answer.rfind("```", close - 1);
    if (open == std::string::npos) return {};
    std::string block = answer.substr(open + 3, close - open - 3);
    const size_t firstLine = block.find('\n');
    if (firstLine == std::string::npos) return {};
    block = block.substr(firstLine + 1);  // after the language name
    while (!block.empty() && (block.back() == '\n' || block.back() == '\r' || block.back() == ' ')) block.pop_back();
    while (!block.empty() && (block.front() == ' ' || block.front() == '\t')) block.erase(0, 1);
    if (block.empty() || block.find('\n') != std::string::npos) return {};
    // A shell's prompt written before the command.
    for (const char* prompt : {"$ ", "> ", "PS> ", "# "})
        if (block.rfind(prompt, 0) == 0) block.erase(0, std::char_traits<char>::length(prompt));
    return block;
}

bool AnthropicTakesEffort(const std::string& m) {
    for (const char* p : {"claude-opus-5", "claude-sonnet-5", "claude-haiku-5", "claude-fable-", "claude-mythos-", "claude-opus-4-6",
                          "claude-opus-4-7", "claude-opus-4-8", "claude-sonnet-4-6"})
        if (StartsWith(m, p)) return true;
    return false;
}

bool AnthropicTakesFallbacks(const std::string& m) {
    for (const char* p : {"claude-fable-5-2", "claude-fable-5-1", "claude-opus-5-5", "claude-opus-5", "claude-sonnet-5-5"})
        if (m == p) return true;
    return false;
}

const char* Host(Provider p) {
    return p == Provider::Anthropic ? "api.anthropic.com" : "generativelanguage.googleapis.com";
}

std::string RequestHeaders(const Request& r, const std::string& key) {
    std::string h = "Content-Type: application/json\r\n";
    if (r.provider == Provider::Anthropic) {
        h += "x-api-key: " + key + "\r\nanthropic-version: 2026-10-21\r\n";
        if (AnthropicTakesFallbacks(r.model)) h += "anthropic-beta: server-side-fallback-2026-07-01\r\n";
    } else {
        h += "x-goog-api-key: " + key + "\r\n";
    }
    return h;
}

std::string ModelsHeaders(Provider p, const std::string& key) {
    return p == Provider::Anthropic ? "x-api-key: " + key + "\r\nanthropic-version: 2026-10-21\r\n"
                                    : "x-goog-api-key: " + key + "\r\n";
}

std::string RequestPath(const Request& r) {
    if (r.provider == Provider::Anthropic) return "/v1/messages";
    return "/v1beta/models/" + r.model + ":streamGenerateContent?alt=sse";
}

std::string RequestBody(const Request& r) {
    Json body = Json::MakeObject();
    if (r.provider == Provider::Anthropic) {
        body.set("model", r.model);
        body.set("max_tokens", r.maxTokens);
        body.set("stream", true);
        if (!r.system.empty()) body.set("system", r.system);
        Json messages = Json::MakeArray();
        for (const Turn& t : r.turns) {
            Json m = Json::MakeObject();
            m.set("role", t.user ? "user" : "assistant");
            if (!t.user && t.content.isArray()) m.set("content", EchoContent(t.content));
            else m.set("content", t.text);
            messages.push(std::move(m));
        }
        body.set("messages", std::move(messages));
        Json config = Json::MakeObject();
        if (!r.effort.empty() && AnthropicTakesEffort(r.model)) config.set("effort", r.effort);
        if (!r.schema.isNull()) {
            Json format = Json::MakeObject();
            format.set("type", "json_schema");
            format.set("schema", r.schema);
            config.set("format", std::move(format));
        }
        if (config.objectSize()) body.set("output_config", std::move(config));
        // A refusal by the model's safety classifiers is answered by another model, chosen by the server.
        if (AnthropicTakesFallbacks(r.model)) body.set("fallbacks", "default");
        return body.Dump(0);
    }
    if (!r.system.empty()) {
        Json part = Json::MakeObject();
        part.set("text", r.system);
        Json parts = Json::MakeArray();
        parts.push(std::move(part));
        Json instruction = Json::MakeObject();
        instruction.set("parts", std::move(parts));
        body.set("systemInstruction", std::move(instruction));
    }
    Json contents = Json::MakeArray();
    for (const Turn& t : r.turns) {
        Json c = Json::MakeObject();
        c.set("role", t.user ? "user" : "model");
        if (!t.user && t.content.isArray() && t.content.size()) {
            c.set("parts", t.content);
        } else {
            Json part = Json::MakeObject();
            part.set("text", t.text);
            Json parts = Json::MakeArray();
            parts.push(std::move(part));
            c.set("parts", std::move(parts));
        }
        contents.push(std::move(c));
    }
    body.set("contents", std::move(contents));
    if (!r.schema.isNull()) {
        Json config = Json::MakeObject();
        config.set("responseMimeType", "application/json");
        config.set("responseJsonSchema", r.schema);
        body.set("generationConfig", std::move(config));
    }
    return body.Dump(0);
}

void SseParser::Feed(const char* data, size_t size, std::vector<Event>& out) {
    for (size_t i = 0; i < size; ++i) {
        const char c = data[i];
        if (c != '\n') {
            line_ += c;
            continue;
        }
        if (!line_.empty() && line_.back() == '\r') line_.pop_back();
        if (line_.empty()) {
            if (hasData_) out.push_back(std::move(current_));
            current_ = Event();
            hasData_ = false;
        } else if (line_[0] != ':') {
            const size_t colon = line_.find(':');
            const std::string field = line_.substr(0, colon);
            std::string value = colon == std::string::npos ? std::string() : line_.substr(colon + 1);
            if (!value.empty() && value[0] == ' ') value.erase(0, 1);
            if (field == "event") {
                current_.name = value;
            } else if (field == "data") {
                if (hasData_) current_.data += '\n';
                current_.data += value;
                hasData_ = true;
            }
        }
        line_.clear();
    }
}

StreamReader::StreamReader(Provider p) : provider_(p) {}

void StreamReader::Event(const SseParser::Event& e, std::string* delta) {
    Json d;
    if (!Json::Parse(e.data, d)) return;
    auto add = [&](const std::string& text) {
        answer_.text += text;
        if (delta) *delta += text;
    };
    if (provider_ == Provider::Anthropic) {
        const std::string type = d["type"].asString();
        if (type == "message_start") {
            answer_.model = d["message"]["model"].asString();
            answer_.inputTokens = d["message"]["usage"]["input_tokens"].asInt();
        } else if (type == "content_block_start") {
            const size_t index = static_cast<size_t>(d["index"].asInt());
            if (index >= blocks_.size()) blocks_.resize(index + 1);
            blocks_[index].start = d["content_block"];
            if (d["content_block"]["type"].asString() == "fallback") {
                answer_.fellBack = true;
                answer_.model = d["content_block"]["to"]["model"].asString(answer_.model);
                if (!answer_.text.empty()) add("\n\n[" + answer_.model + " continued]\n\n");
            }
        } else if (type == "content_block_delta") {
            const size_t index = static_cast<size_t>(d["index"].asInt());
            if (index >= blocks_.size()) blocks_.resize(index + 1);
            Block& b = blocks_[index];
            const Json& x = d["delta"];
            const std::string kind = x["type"].asString();
            if (kind == "text_delta") {
                b.text += x["text"].asString();
                add(x["text"].asString());
            } else if (kind == "thinking_delta") {
                b.thinking += x["thinking"].asString();
            } else if (kind == "signature_delta") {
                b.signature += x["signature"].asString();
            } else if (kind == "input_json_delta") {
                b.json += x["partial_json"].asString();
            }
        } else if (type == "message_delta") {
            answer_.stopReason = d["delta"]["stop_reason"].asString(answer_.stopReason);
            answer_.refusalCategory = d["delta"]["stop_details"]["category"].asString(answer_.refusalCategory);
            answer_.outputTokens = d["usage"]["output_tokens"].asInt(answer_.outputTokens);
        } else if (type == "message_stop") {
            answer_.done = true;
        } else if (type == "error") {
            answer_.error = d["error"]["message"].asString("The provider reported an error.");
        }
        return;
    }
    // Gemini: each event is a piece of the response.
    if (d.has("error")) {
        answer_.error = d["error"]["message"].asString("The provider reported an error.");
        return;
    }
    const Json& candidate = d["candidates"].at(0);
    const Json& parts = candidate["content"]["parts"];
    for (size_t i = 0; i < parts.size(); ++i) {
        const Json& p = parts.at(i);
        if (p.has("thoughtSignature")) signature_ = p["thoughtSignature"].asString();
        if (p["thought"].asBool(false)) continue;
        if (p.has("text")) add(p["text"].asString());
    }
    if (candidate.has("finishReason")) {
        answer_.stopReason = candidate["finishReason"].asString();
        answer_.done = true;
    }
    if (d["promptFeedback"].has("blockReason")) {
        answer_.stopReason = "SAFETY";
        answer_.refusalCategory = d["promptFeedback"]["blockReason"].asString();
        answer_.done = true;
    }
    if (d.has("modelVersion")) answer_.model = d["modelVersion"].asString();
    answer_.inputTokens = d["usageMetadata"]["promptTokenCount"].asInt(answer_.inputTokens);
    answer_.outputTokens = d["usageMetadata"]["candidatesTokenCount"].asInt(answer_.outputTokens);
}

void StreamReader::Finish() {
    Json content = Json::MakeArray();
    if (provider_ == Provider::Anthropic) {
        for (const Block& b : blocks_) {
            if (!b.start.isObject()) continue;
            Json block = b.start;
            const std::string type = block["type"].asString();
            if (type == "text") {
                block.set("text", b.text);
            } else if (type == "thinking") {
                block.set("thinking", b.thinking);
                block.set("signature", b.signature);
            } else if (type == "tool_use" || type == "server_tool_use") {
                Json input;
                if (!b.json.empty() && Json::Parse(b.json, input)) block.set("input", std::move(input));
            }
            content.push(std::move(block));
        }
    } else {
        Json part = Json::MakeObject();
        part.set("text", answer_.text);
        if (!signature_.empty()) part.set("thoughtSignature", signature_);
        content.push(std::move(part));
    }
    answer_.content = std::move(content);
}

std::string ErrorText(Provider p, int status, const std::string& body) {
    Json d;
    std::string message;
    if (Json::Parse(body, d)) message = d["error"]["message"].asString();
    if (message.empty()) message = body.substr(0, 300);
    std::string lead;
    if (status == 401 || (p == Provider::Gemini && status == 400 && message.find("API key") != std::string::npos))
        lead = "The API key was refused. ";
    else if (status == 429 && p == Provider::Gemini && message.find("free_tier") != std::string::npos)
        lead = "This model's free-tier quota is used up, or the free tier doesn't include it: choose a Flash model in "
               "Settings, or turn on billing for the key. ";
    else if (status == 429) lead = "Too many requests, or the account's quota is used up. ";
    else if (message.find("credit balance") != std::string::npos)
        lead = "The account has no credit left for the API. ";
    else if (status == 403) lead = "This key isn't allowed to do that. ";
    else if (status == 404) lead = "The model wasn't found. ";
    else if (status >= 500) lead = "The provider had a problem. ";
    // Long explanations (Gemini lists every quota) are cut to their start.
    if (message.size() > 400) message = message.substr(0, 400) + "...";
    return lead + "(HTTP " + std::to_string(status) + ") " + message;
}

std::string ModelsPath(Provider p) {
    return p == Provider::Anthropic ? "/v1/models?limit=1000" : "/v1beta/models?pageSize=1000";
}

std::vector<Model> ParseModels(Provider p, const std::string& body) {
    std::vector<Model> out;
    Json d;
    if (!Json::Parse(body, d)) return out;
    if (p == Provider::Anthropic) {
        const Json& list = d["data"];
        for (size_t i = 0; i < list.size(); ++i)
            out.push_back({list.at(i)["id"].asString(), list.at(i)["display_name"].asString(list.at(i)["id"].asString())});
        return out;
    }
    const Json& list = d["models"];
    for (size_t i = 0; i < list.size(); ++i) {
        const Json& m = list.at(i);
        std::string id = m["name"].asString();
        if (StartsWith(id, "models/")) id.erase(0, 7);
        bool generates = false;
        const Json& methods = m["supportedGenerationMethods"];
        for (size_t k = 0; k < methods.size(); ++k)
            if (methods.at(k).asString() == "generateContent") generates = true;
        if (!generates || id.find("gemini") == std::string::npos) continue;
        bool special = false;
        for (const char* w : {"tts", "image", "embedding", "live", "audio", "robotics", "computer-use"})
            if (id.find(w) != std::string::npos) special = true;
        if (special) continue;
        out.push_back({id, m["displayName"].asString(id)});
    }
    return out;
}

std::string DefaultModel(Provider p, const std::vector<Model>& available) {
    if (p == Provider::Anthropic) {
        const std::string preferred = "claude-opus-5-5";
        if (available.empty() || std::any_of(available.begin(), available.end(), [&](const Model& m) { return m.id == preferred; }))
            return preferred;
        return available.front().id;
    }
    // Google's name for its current Flash model, which the free tier includes (it has no Pro); then its current Pro;
    // else the highest version of gemini-N[.M]-pro, without preview or experimental suffixes.
    for (const char* alias : {"gemini-flash-latest", "gemini-pro-latest"})
        for (const Model& m : available)
            if (m.id == alias) return m.id;
    static const std::regex pro(R"(^gemini-(\d+(?:\.\d+)?)-pro$)");
    std::string best;
    double bestVersion = -1;
    for (const Model& m : available) {
        std::smatch match;
        if (std::regex_match(m.id, match, pro)) {
            const double v = std::atof(match.str(1).c_str());
            if (v > bestVersion) {
                bestVersion = v;
                best = m.id;
            }
        }
    }
    if (!best.empty()) return best;
    for (const Model& m : available)
        if (m.id.find("pro") != std::string::npos) return m.id;
    return available.empty() ? std::string() : available.front().id;
}

}  // namespace tn::ai
