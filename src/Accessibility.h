// Screen reader support via Windows UI Automation (IRawElementProviderSimple + ITextProvider + ITextRangeProvider +
// live notifications), plus portable accessible label and text-range helpers for unit tests.
#pragma once

#include <cstddef>
#include <functional>
#include <string>

#include "Terminal.h"
#include "Win32Common.h"

namespace tn {

// Logical text unit matching UI Automation TextUnit values (Character=0, Format=1, Word=2, Line=3, Paragraph=4, Page=5, Document=6).
enum class AccessibleTextUnit {
    Character = 0,
    Word = 2,
    Line = 3,
    Document = 6,
};

struct AccessibleSnapshot {
    std::wstring name;
    std::wstring text;
    int cursorOffset = 0;
    int selStart = 0;
    int selEnd = 0;
    int visibleStart = 0;
    int visibleEnd = 0;
};

// Builds a concise screen-reader label for the active terminal window (hiding paths in privacy mode).
std::string BuildAccessibleWindowName(const std::string& title, const std::string& section, const std::string& cwd,
                                      bool privacyMode, bool recording, bool elevated);

// Builds a screen-reader announcement for command palette / menu / picker navigation.
std::string BuildOverlayAnnouncement(const std::string& modeName, const std::string& selectedLabel, int selectedIndex,
                                     int totalItems);

// Extracts visible rows plus a bounded scrollback tail from `term` into a flat UTF-16 buffer with cursor/viewport offsets.
AccessibleSnapshot BuildTerminalSnapshot(const Terminal& term, size_t maxScrollbackLines = 200);

// Pure text-range navigation helpers used by ITextRangeProvider and unit tests.
void ExpandAccessibleRange(const std::wstring& text, int& start, int& end, AccessibleTextUnit unit);
int MoveAccessibleOffset(const std::wstring& text, int offset, AccessibleTextUnit unit, int count);

#ifdef _WIN32
class TerminalUiaProvider;

// Owns a COM-refcounted TerminalUiaProvider attached to a window HWND; disconnects cleanly on destruction.
class TerminalAccessibility {
public:
    TerminalAccessibility() = default;
    ~TerminalAccessibility();
    TerminalAccessibility(const TerminalAccessibility&) = delete;
    TerminalAccessibility& operator=(const TerminalAccessibility&) = delete;

    void Attach(HWND hwnd, std::function<AccessibleSnapshot()> readSnapshot);
    void Detach();

    // Handles WM_GETOBJECT when static_cast<long>(lParam) == UiaRootObjectId; returns true if handled.
    bool HandleGetObject(WPARAM wParam, LPARAM lParam, LRESULT& resultOut);

    // No-ops when no UI Automation client is listening.
    void NotifyTextChanged();
    void NotifySelectionChanged();
    void NotifyNameChanged();
    void Announce(const std::string& message, bool important = false);

private:
    HWND hwnd_ = nullptr;
    TerminalUiaProvider* provider_ = nullptr;  // COM-owned (AddRef'd)
    uint64_t lastTextNotifyMs_ = 0;
};
#endif

}  // namespace tn
