// Window, dialog and subclass procedures that an exception can't get out of: Windows' own code is what calls them, and
// an exception mustn't cross it. It is written to the error log, and said if it came from something the user did.
//
//   wc.lpfnWndProc = GuardedWindowProc<Proc>;
#pragma once

#include "ErrorLog.h"
#include "Utf.h"
#include "Win32Common.h"

#include <commctrl.h>

namespace tn {

// In a catch block of a window procedure.
inline void ReportWindowError(HWND hwnd, UINT msg) noexcept {
    try {
        const std::string why = CurrentExceptionText();
        LogError("An unexpected error in a window (message " + std::to_string(msg) + ")", why);
        if (msg == WM_PAINT) ValidateRect(hwnd, nullptr);  // or it is asked to paint again at once, for ever
        // Only for what the user chose, not for what comes by itself, such as painting.
        if (msg == WM_COMMAND || msg == WM_NOTIFY || msg == WM_INITDIALOG)
            MessageBoxW(hwnd,
                        Utf8ToWide("That didn't work because of an unexpected error:\n\n" + why +
                                   "\n\nTermi-nous goes on. It is in the error log: Open Error Log in the command palette.")
                            .c_str(),
                        L"Termi-nous", MB_ICONWARNING);
    } catch (...) {
    }
}

template <auto Proc>
LRESULT CALLBACK GuardedWindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    try {
        return Proc(hwnd, msg, wParam, lParam);
    } catch (...) {
        ReportWindowError(hwnd, msg);
        return msg == WM_CREATE ? -1 : 0;
    }
}

template <auto Proc>
INT_PTR CALLBACK GuardedDialogProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    try {
        return Proc(hwnd, msg, wParam, lParam);
    } catch (...) {
        ReportWindowError(hwnd, msg);
        return FALSE;
    }
}

template <auto Proc>
LRESULT CALLBACK GuardedSubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data) {
    try {
        return Proc(hwnd, msg, wParam, lParam, id, data);
    } catch (...) {
        ReportWindowError(hwnd, msg);
        return 0;
    }
}

}  // namespace tn
