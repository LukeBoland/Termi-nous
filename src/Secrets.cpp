#include "Secrets.h"

#include <regex>

namespace tn {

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

}  // namespace

std::string RedactSecrets(const std::string& text, int* count) {
    using std::regex;
    constexpr auto ecma = regex::ECMAScript, icase = regex::ECMAScript | regex::icase;
    static const regex privateKey(R"(-----BEGIN [A-Z0-9 ]*PRIVATE KEY(?: BLOCK)?-----[\s\S]*?(-----END [A-Z0-9 ]*PRIVATE KEY(?: BLOCK)?-----|$))", ecma);
    static const regex tokens(
        R"(\b(sk-ant-[A-Za-z0-9_\-]{16,}|sk-(proj-)?[A-Za-z0-9_\-]{20,}|gh[pousr]_[A-Za-z0-9]{30,}|github_pat_[A-Za-z0-9_]{30,})"
        R"(|glpat-[A-Za-z0-9_\-]{20,}|(AKIA|ASIA)[0-9A-Z]{16}|AIza[0-9A-Za-z_\-]{35}|xox[abprs]-[A-Za-z0-9\-]{10,}|tnat_[0-9a-f]{64})"
        R"(|(sk|rk)_(live|test)_[A-Za-z0-9]{16,}|eyJ[A-Za-z0-9_\-]{8,}\.eyJ[A-Za-z0-9_\-]{8,}\.[A-Za-z0-9_\-]{8,}))",
        ecma);
    // Digest has several parts, with quotes and commas: the rest of the line.
    static const regex digest(R"((authorization["']?\s*[:=]\s*["']?digest\s+)(?!\[REDACTED\])[^\r\n]+)", icase);
    // Passwords given to programs whose option for them has no telling name.
    static const regex userPassword(R"((\bcurl(?:\.exe)?\s(?:[^\r\n]{0,500}?\s)?(?:-u|--user|--proxy-user)(?:=|\s*)["']?[^\s:"']+:)(?!\[REDACTED\])[^\s"']+)", icase);
    static const regex sshpass(R"((\bsshpass(?:\.exe)?\s+-p\s*)(?!\[REDACTED\])("[^"\n]*"|'[^'\n]*'|[^\s"']+))", icase);
    static const regex authorization(R"(((?:authorization|proxy-authorization)["']?\s*[:=]\s*["']?(?:(?:bearer|basic|token|digest)\s+)?)[^\s"',;]+)", icase);
    static const regex bearer(R"((\bbearer\s+)[A-Za-z0-9._~+/=\-]{12,})", icase);
    static const regex urlPassword(R"(([a-z0-9+.\-]://[^\s:/@]*:)[^\s@/]+@)", icase);
    static const regex option(R"((--?(?:password|passwd|pass|token|secret|api-?key|access-?key|client-?secret)(?:=|\s+))(?!\[REDACTED\])("[^"\n]*"|'[^'\n]*'|[^\s"']+))", icase);
    // What comes before the word, such as DB_ (or a URL's scheme, above), isn't matched: looking for it would make a long unbroken run of letters
    // (such as base64) take time that grows with its square, until the search gives up by throwing.
    static const regex setting(
        R"(((?:password|passwd|pwd|secret|token|api[_\-]?key|apikey|access[_\-]?key|private[_\-]?key|credential)s?[\w.\-]{0,64}["']?\s*[:=]\s*)(?!\[REDACTED\])("[^"\\\n]*(?:\\.[^"\\\n]*)*"|"[^"\n]*"|'[^'\n]*'|[^\s;,"'<>]+))",
        icase);
    int n = 0;
    std::string out;
    try {
        out = Replace(text, privateKey, 0, "[REDACTED PRIVATE KEY]", n);
        out = Replace(out, tokens, 0, "[REDACTED]", n);
        out = Replace(out, digest, 1, "[REDACTED]", n);
        out = Replace(out, userPassword, 1, "[REDACTED]", n);
        out = Replace(out, sshpass, 1, "[REDACTED]", n);
        out = Replace(out, authorization, 1, "[REDACTED]", n);
        out = Replace(out, bearer, 1, "[REDACTED]", n);
        out = Replace(out, urlPassword, 1, "[REDACTED]@", n);
        out = Replace(out, option, 1, "[REDACTED]", n);
        out = Replace(out, setting, 1, "[REDACTED]", n);
    } catch (const std::regex_error&) {
        // Text that can't be searched isn't passed on unsearched.
        out = "[REDACTED: this text couldn't be checked for secrets]";
        n = 1;
    }
    if (count) *count = n;
    return out;
}

}  // namespace tn
