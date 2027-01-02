// Small helpers for dialogs built in memory, without a resource script: a template builder, text in and out of
// controls, and report lists.
#pragma once

#include "Win32Common.h"

#include <commctrl.h>

#include <algorithm>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

#include "Utf.h"

namespace tn {

inline constexpr const wchar_t* kButton = L"Button";
inline constexpr const wchar_t* kEditBox = L"Edit";
inline constexpr const wchar_t* kStatic = L"Static";
inline constexpr const wchar_t* kComboBox = L"ComboBox";
inline constexpr WORD kNoId = 0xFFFF;

// Builds a dialog template in memory.
class TemplateBuilder {
public:
    TemplateBuilder(const wchar_t* title, DWORD style, short x, short y, short width, short height, DWORD exStyle = 0) {
        DLGTEMPLATE t{};
        t.style = style | DS_SHELLFONT;
        t.dwExtendedStyle = exStyle;
        t.x = x;
        t.y = y;
        t.cx = width;
        t.cy = height;
        Append(&t, sizeof(t));
        Word(0);  // no menu
        Word(0);  // default dialog class
        Text(title);
        Word(9);
        Text(L"Segoe UI");
    }

    void Add(const wchar_t* cls, const wchar_t* text, WORD id, DWORD style, short x, short y, short w, short h,
             DWORD exStyle = 0) {
        while (data_.size() % 2) data_.push_back(0);  // items are DWORD aligned
        DLGITEMTEMPLATE t{};
        t.style = WS_CHILD | WS_VISIBLE | style;
        t.dwExtendedStyle = exStyle;
        t.x = x;
        t.y = y;
        t.cx = w;
        t.cy = h;
        t.id = id;
        Append(&t, sizeof(t));
        Text(cls);
        Text(text);
        Word(0);  // no creation data
        ++reinterpret_cast<DLGTEMPLATE*>(data_.data())->cdit;
    }

    const DLGTEMPLATE* get() const { return reinterpret_cast<const DLGTEMPLATE*>(data_.data()); }

private:
    void Word(WORD w) { data_.push_back(w); }
    void Text(const wchar_t* s) {
        do Word(static_cast<WORD>(*s));
        while (*s++);
    }
    void Append(const void* p, size_t bytes) {
        const WORD* w = static_cast<const WORD*>(p);
        data_.insert(data_.end(), w, w + bytes / sizeof(WORD));
    }

    std::vector<WORD> data_;
};

inline std::string GetText(HWND hwnd, int id) {
    HWND control = GetDlgItem(hwnd, id);
    std::wstring text(static_cast<size_t>(GetWindowTextLengthW(control)) + 1, L'\0');
    text.resize(static_cast<size_t>(GetWindowTextW(control, text.data(), static_cast<int>(text.size()))));
    size_t first = text.find_first_not_of(L" \t"), last = text.find_last_not_of(L" \t");
    return first == std::wstring::npos ? std::string() : WideToUtf8(text.substr(first, last - first + 1));
}

// A password box's: spaces round it are part of it, and no copy is left behind.
inline std::string GetSecretText(HWND hwnd, int id) {
    HWND control = GetDlgItem(hwnd, id);
    std::wstring text(static_cast<size_t>(GetWindowTextLengthW(control)) + 1, L'\0');
    const int length = GetWindowTextW(control, text.data(), static_cast<int>(text.size()));
    std::string secret = WideToUtf8(text.substr(0, 0).append(text.data(), static_cast<size_t>(length)));
    SecureZeroMemory(text.data(), text.size() * sizeof(wchar_t));
    return secret;
}

inline void SetText(HWND hwnd, int id, const std::string& text) { SetDlgItemTextW(hwnd, id, Utf8ToWide(text).c_str()); }

inline void CenterOnOwner(HWND hwnd) {
    const HWND owner = GetParent(hwnd);
    SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);  // like its owner
    RECT a{}, b{};
    if (owner && GetWindowRect(owner, &a) && GetWindowRect(hwnd, &b)) {
        SetWindowPos(hwnd, nullptr, (a.left + a.right - (b.right - b.left)) / 2,
                     (a.top + a.bottom - (b.bottom - b.top)) / 2, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

// Puts text in a row of a report list, adding the row with its first column.
inline void SetRow(HWND list, int row, std::initializer_list<std::wstring> cells) {
    int column = 0;
    for (const auto& text : cells) {
        LVITEMW item{};
        item.mask = LVIF_TEXT;
        item.iItem = row;
        item.iSubItem = column;
        item.pszText = const_cast<wchar_t*>(text.c_str());
        SendMessageW(list, column == 0 ? LVM_INSERTITEMW : LVM_SETITEMW, 0, reinterpret_cast<LPARAM>(&item));
        ++column;
    }
}

inline void SelectRow(HWND list, int row, int count) {
    if (count == 0) return;
    row = std::clamp(row, 0, count - 1);
    LVITEMW item{};
    item.stateMask = item.state = LVIS_SELECTED | LVIS_FOCUSED;
    SendMessageW(list, LVM_SETITEMSTATE, static_cast<WPARAM>(row), reinterpret_cast<LPARAM>(&item));
    SendMessageW(list, LVM_ENSUREVISIBLE, static_cast<WPARAM>(row), FALSE);
}

inline void SetColumns(HWND list, std::initializer_list<std::pair<const wchar_t*, int>> columns) {
    SendMessageW(list, LVM_SETEXTENDEDLISTVIEWSTYLE, 0, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    RECT rc{};
    GetClientRect(list, &rc);
    const int width = rc.right - GetSystemMetricsForDpi(SM_CXVSCROLL, GetDpiForWindow(list));
    int i = 0;
    for (const auto& [title, percent] : columns) {
        LVCOLUMNW c{};
        c.mask = LVCF_TEXT | LVCF_WIDTH;
        c.cx = width * percent / 100;
        c.pszText = const_cast<wchar_t*>(title);
        SendMessageW(list, LVM_INSERTCOLUMNW, static_cast<WPARAM>(i++), reinterpret_cast<LPARAM>(&c));
    }
}

// --- Filter-as-you-type combobox -------------------------------------------------------------
// An editable combobox (CBS_DROPDOWN) narrows its list, as the user types, to the entries that
// contain what was typed (case-insensitive), and keeps the list open. A fixed-list combobox
// (CBS_DROPDOWNLIST) already jumps to what is typed, so it is left alone.
namespace ComboFilter {
struct State {
    std::vector<std::wstring> items;  // the whole list, to narrow from
    bool active = false;              // the list is narrowed now
    bool busy = false;                // our own edits, not to be read back
};
inline LRESULT CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR ref) {
    auto* s = reinterpret_cast<State*>(ref);
    if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(hwnd, Proc, id);
        delete s;
        return DefSubclassProc(hwnd, msg, wParam, lParam);
    }
    if (msg == CB_RESETCONTENT && !s->busy) {  // emptied from elsewhere: start over next time
        s->items.clear();
        s->active = false;
    } else if (msg == WM_COMMAND && HIWORD(wParam) == EN_CHANGE && !s->busy) {
        std::wstring typed(static_cast<size_t>(GetWindowTextLengthW(hwnd)) + 1, L'\0');
        typed.resize(static_cast<size_t>(GetWindowTextW(hwnd, typed.data(), static_cast<int>(typed.size()))));
        const bool wasNarrowed = s->active;
        if (!s->active) {  // the list it has now is the whole list
            s->items.clear();
            const LRESULT count = SendMessageW(hwnd, CB_GETCOUNT, 0, 0);
            for (LRESULT i = 0; i < count; ++i) {
                const LRESULT length = SendMessageW(hwnd, CB_GETLBTEXTLEN, i, 0);
                if (length <= 0) continue;
                std::wstring item(static_cast<size_t>(length) + 1, L'\0');
                SendMessageW(hwnd, CB_GETLBTEXT, i, reinterpret_cast<LPARAM>(item.data()));
                item.resize(static_cast<size_t>(length));
                s->items.push_back(std::move(item));
            }
            s->active = true;
        }
        if (s->items.empty()) {  // nothing to narrow: leave the box as it is
            s->active = false;
            return DefSubclassProc(hwnd, msg, wParam, lParam);
        }
        std::wstring needle = typed;
        if (!needle.empty()) CharLowerBuffW(needle.data(), static_cast<DWORD>(needle.size()));
        const bool exact = std::find(s->items.begin(), s->items.end(), typed) != s->items.end();
        if (exact && !wasNarrowed) {  // a whole entry while the full list is on show: nothing to do
            s->active = false;
            return DefSubclassProc(hwnd, msg, wParam, lParam);
        }
        int matches = 0;
        const LRESULT sel = SendMessageW(hwnd, CB_GETEDITSEL, 0, 0);  // the caret, to put back
        s->busy = true;
        SendMessageW(hwnd, CB_RESETCONTENT, 0, 0);
        if (exact) {  // a whole entry, chosen or typed in full: show everything again
            for (const auto& item : s->items) SendMessageW(hwnd, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(item.c_str()));
            s->active = false;
        } else {
            for (const auto& item : s->items) {
                if (!needle.empty()) {
                    std::wstring lowered = item;
                    CharLowerBuffW(lowered.data(), static_cast<DWORD>(lowered.size()));
                    if (lowered.find(needle) == std::wstring::npos) continue;
                }
                SendMessageW(hwnd, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(item.c_str()));
                ++matches;
            }
        }
        SetWindowTextW(hwnd, typed.c_str());  // CB_RESETCONTENT emptied the edit box too
        if (!exact && matches > 0) {
            SendMessageW(hwnd, CB_SHOWDROPDOWN, TRUE, 0);
            SetWindowTextW(hwnd, typed.c_str());  // the dropdown auto-appended a match: put the text back
        }
        SendMessageW(hwnd, CB_SETEDITSEL, 0, sel);  // ...and leave the caret where the user had it
        s->busy = false;
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}
}  // namespace ComboFilter

// Turns on filter-as-you-type for one editable combobox. Call after the list is filled.
inline void EnableComboFilter(HWND combo) {
    if (!combo || (GetWindowLongW(combo, GWL_STYLE) & CBS_DROPDOWNLIST) != CBS_DROPDOWN) return;
    SetWindowSubclass(combo, ComboFilter::Proc, 0, reinterpret_cast<DWORD_PTR>(new ComboFilter::State{}));
}

}  // namespace tn
