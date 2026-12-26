// The window that shows a help file (help\<file>.md next to the program) at one of its sections: what the Help button
// on an error opens. One window, used again for the next. For the window's thread.
#pragma once

#include <string>

#include "../plugins/inspector/Markdown.h"

namespace tn {

// The text of the document's heading that `section` names: the one that is it, or else the first that begins with it.
// Empty if there is none.
inline std::string HelpHeading(const inspect::md::Block& document, const std::string& section) {
    std::string begins;
    for (const auto& block : document.children) {
        if (block.kind != inspect::md::Block::Heading) continue;
        const std::string text = inspect::md::PlainText(block.inlines);
        if (text == section) return text;
        if (begins.empty() && !section.empty() && text.rfind(section, 0) == 0) begins = text;
    }
    return begins;
}

// Whether there is a help file of this name (a plugin's id, or "termi-nous").
bool HelpExists(const std::string& file);

// Shows it at the section, or at its start if it has no such section.
void ShowHelpWindow(const std::string& file, const std::string& section);

}  // namespace tn
