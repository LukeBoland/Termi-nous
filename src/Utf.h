// Portable UTF-8 / UTF-16 / UTF-32 helpers (no Windows dependencies).
#pragma once
#include <cstdint>
#include <string>

namespace tn {

inline void AppendUtf8(std::string& out, char32_t cp) {
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

// Whether a character read from `more` bytes after the first is one UTF-8 can have: not one written longer than it needs
// to be (which could hide, say, an escape character), half of a UTF-16 pair, or past the last there is.
inline bool IsUtf8Codepoint(char32_t cp, int more) {
    return cp >= (more == 1 ? 0x80u : more == 2 ? 0x800u : more == 3 ? 0x10000u : 0u) && (cp < 0xD800 || cp > 0xDFFF) && cp <= 0x10FFFF;
}

inline void AppendWide(std::wstring& out, char32_t cp) {
    if constexpr (sizeof(wchar_t) == 2) {
        if (cp >= 0x10000) {
            cp -= 0x10000;
            out += static_cast<wchar_t>(0xD800 + (cp >> 10));
            out += static_cast<wchar_t>(0xDC00 + (cp & 0x3FF));
            return;
        }
    }
    out += static_cast<wchar_t>(cp);
}

inline std::u32string DecodeUtf8(const std::string& s) {
    std::u32string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        unsigned char b = static_cast<unsigned char>(s[i]);
        char32_t cp = 0xFFFD;
        int need = 0;
        if (b < 0x80) { cp = b; }
        else if ((b & 0xE0) == 0xC0) { cp = b & 0x1F; need = 1; }
        else if ((b & 0xF0) == 0xE0) { cp = b & 0x0F; need = 2; }
        else if ((b & 0xF8) == 0xF0) { cp = b & 0x07; need = 3; }
        ++i;
        for (int k = 0; k < need; ++k, ++i) {
            if (i >= s.size() || (static_cast<unsigned char>(s[i]) & 0xC0) != 0x80) { cp = 0xFFFD; break; }
            cp = (cp << 6) | (static_cast<unsigned char>(s[i]) & 0x3F);
        }
        out += IsUtf8Codepoint(cp, need) ? cp : 0xFFFD;
    }
    return out;
}

inline std::u32string DecodeWide(const std::wstring& w) {
    std::u32string out;
    out.reserve(w.size());
    for (size_t i = 0; i < w.size(); ++i) {
        char32_t c = static_cast<char32_t>(w[i]);
        if constexpr (sizeof(wchar_t) == 2) {
            if (c >= 0xD800 && c <= 0xDBFF && i + 1 < w.size()) {
                char32_t lo = static_cast<char32_t>(w[i + 1]);
                if (lo >= 0xDC00 && lo <= 0xDFFF) {
                    c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00);
                    ++i;
                }
            }
        }
        out += c;
    }
    return out;
}

inline std::string WideToUtf8(const std::wstring& w) {
    std::string out;
    out.reserve(w.size());
    for (char32_t c : DecodeWide(w)) AppendUtf8(out, c);
    return out;
}

inline std::wstring Utf8ToWide(const std::string& s) {
    std::wstring out;
    out.reserve(s.size());
    for (char32_t c : DecodeUtf8(s)) AppendWide(out, c);
    return out;
}

inline std::wstring U32ToWide(const std::u32string& s) {
    std::wstring out;
    for (char32_t c : s) AppendWide(out, c);
    return out;
}

}  // namespace tn
