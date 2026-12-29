// What is pasted into a session.
#pragma once

#include <string>

namespace tn {

// One line copied with a line break after it, as password managers and some web pages copy it: the line without it,
// so pasting a password or a command doesn't press Enter as well (and isn't stopped to ask, as a paste of several
// lines is). Anything else, including several lines or only line breaks, as it is.
std::wstring TrimPastedLine(const std::wstring& text);

// Text (UTF-8) as it is sent to a session to be typed there, in bracketed paste's marks where the program asked for
// them. Without the escape characters in it (ESC, and U+009B, which means ESC [): they could end the marks early, so
// that the rest is taken as typed, or press keys the text doesn't show.
std::string PasteBytes(const std::string& text, bool bracketed);

}  // namespace tn
