// The Help button on errors: where in the help files an error is explained, and message boxes that open it there.
//
// The help files are HELP.MD (Termi-nous' own) and plugins\<id>\HELP.MD, which the build puts next to the program as
// help\termi-nous.md and help\<id>.md. core_tests checks that every section named with HelpAt{...} is in its file.
#pragma once

#include <string>

#include "Win32Common.h"

namespace tn {

struct HelpAt {
    const char* section;         // how a heading of the file begins, without its Markdown
    const char* file = nullptr;  // null: that of the program or plugin this code is in
};

inline constexpr HelpAt kHelpTrouble{"If something goes wrong"};  // in every help file
// What a plugin's settings can't be saved for has to do with settings.json, not with the plugin.
inline constexpr HelpAt kHelpSettingsFile{"Settings that can't be read or saved", "termi-nous"};

// Opens the help: set by the program for itself, and by PluginKit.h for each plugin. Each module has its own.
using HelpOpener = void (*)(const HelpAt& help);
inline HelpOpener& OpenHelpWith() {
    static HelpOpener opener = nullptr;
    return opener;
}
inline void OpenHelp(const HelpAt& help) {
    if (OpenHelpWith()) OpenHelpWith()(help);
}

// A message box for something that went wrong, with a Help button (F1 too) that opens the help and leaves the box up.
inline int ErrorBox(HWND owner, const std::wstring& text, const HelpAt& help, const wchar_t* title = L"Termi-nous",
                    UINT flags = MB_ICONWARNING) {
    // The box's own dwContextHelpId is cut to 32 bits on the way to the callback, too few for a pointer. A box can come
    // up over another, so the one before is put back.
    static thread_local const HelpAt* current = nullptr;
    const HelpAt* const before = current;
    current = &help;
    MSGBOXPARAMSW box{};
    box.cbSize = sizeof(box);
    box.hwndOwner = owner;
    box.lpszText = text.c_str();
    box.lpszCaption = title;
    box.dwStyle = flags | (OpenHelpWith() ? MB_HELP : 0);
    box.lpfnMsgBoxCallback = [](HELPINFO*) {
        const auto ofBox = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        OpenHelp(*current);
        SetThreadDpiAwarenessContext(ofBox);
    };
    // Scaled as a whole by Windows, as MessageBoxW's boxes are. Left to scale itself, this call's box has a stray grey
    // band under its text on a monitor whose scaling isn't the one Windows started with.
    const auto callers = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_SYSTEM_AWARE);
    const int button = MessageBoxIndirectW(&box);
    SetThreadDpiAwarenessContext(callers);
    current = before;
    return button;
}

}  // namespace tn
