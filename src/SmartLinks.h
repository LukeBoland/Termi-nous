// Recognising hyperlinks in a terminal pane: OSC 8 hyperlinks (Cell::link) and plain
// http:// and https:// addresses typed in the text. Ctrl+Click follows one, and the mouse
// over one shows "Ctrl+Click to follow" and a hand cursor.
#pragma once

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>

#include "Session.h"
#include "Utf.h"

namespace tn {

// The target of a link covering (absLine, col) in `pane`, or "" if the cell isn't part of one.
inline std::string LinkTargetAt(const PaneSession& pane, int64_t absLine, int col) {
    const Terminal& term = pane.terminal();
    const Line& line = term.GetLine(absLine);
    if (col >= 0 && static_cast<size_t>(col) < line.cells.size()) {
        const uint16_t link = line.cells[static_cast<size_t>(col)].link;
        if (link != 0) {
            const std::string& uri = term.LinkTarget(link);
            return uri.empty() ? std::string() : uri;
        }
    }
    // A plain web address: the token around the cell.
    const std::u32string text = term.LineText(absLine);
    if (col < 0 || static_cast<size_t>(col) >= text.size()) return {};
    auto isTokenChar = [](char32_t c) {
        return c > U' ' && std::u32string_view(U"\"'<>()[]").find(c) == std::u32string_view::npos;
    };
    size_t l = static_cast<size_t>(col), r = static_cast<size_t>(col);
    while (l > 0 && isTokenChar(text[l - 1])) --l;
    while (r < text.size() && isTokenChar(text[r])) ++r;
    const std::string token = WideToUtf8(U32ToWide(text.substr(l, r - l)));
    if (token.rfind("http://", 0) == 0 || token.rfind("https://", 0) == 0) return token;
    return {};
}

// Whether a link's target is one the default browser opens (or the mail or FTP program, for
// mailto: and ftp:): the kinds a Ctrl+Click follows.
inline bool IsWebTarget(const std::string& uri) {
    std::string scheme = uri.substr(0, uri.find(':'));
    std::transform(scheme.begin(), scheme.end(), scheme.begin(),
                   [](char ch) { return static_cast<char>(std::tolower(static_cast<unsigned char>(ch))); });
    return scheme == "http" || scheme == "https" || scheme == "mailto" || scheme == "ftp";
}

}  // namespace tn
