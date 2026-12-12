// What is pasted into a session.
#pragma once

#include <string>

namespace tn {

// One line copied with a line break after it, as password managers and some web pages copy it: the line without it,
// so pasting a password or a command doesn't press Enter as well (and isn't stopped to ask, as a paste of several
// lines is). Anything else, including several lines or only line breaks, as it is.
std::wstring TrimPastedLine(const std::wstring& text);

}  // namespace tn
