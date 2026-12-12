#include "Paste.h"

namespace tn {

std::wstring TrimPastedLine(const std::wstring& text) {
    size_t end = text.size();
    while (end > 0 && (text[end - 1] == L'\n' || text[end - 1] == L'\r')) --end;
    if (end == text.size() || end == 0) return text;  // no line break at the end, or nothing but line breaks
    // Only one line break at the end: "\n", "\r" or "\r\n". More (a blank line after it) is kept, as typed.
    const size_t breaks = text.size() - end;
    const bool one = breaks == 1 || (breaks == 2 && text[end] == L'\r' && text[end + 1] == L'\n');
    if (!one) return text;
    if (text.find_first_of(L"\r\n") < end) return text;  // several lines
    return text.substr(0, end);
}

}  // namespace tn
