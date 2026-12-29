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


}  // namespace tn
