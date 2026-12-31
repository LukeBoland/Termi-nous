// Common Windows includes and application-wide message identifiers.
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <d2d1.h>
#include <dwrite_1.h>
#include <wrl/client.h>

#include <string>

namespace tn {

using Microsoft::WRL::ComPtr;

// Posted by session reader threads (coalesced) when new output is available.
constexpr UINT WM_APP_SESSION_OUTPUT = WM_APP + 1;
// Posted when a session's process or connection has ended.
constexpr UINT WM_APP_SESSION_EXIT = WM_APP + 2;
// Tray icon callback (used for toast/balloon notifications).
constexpr UINT WM_APP_TRAY = WM_APP + 3;
// Posted by KeyHook with the hotkey id in wParam, like WM_HOTKEY.
constexpr UINT WM_APP_HOTKEY = WM_APP + 4;
// Posted by a DetachedWindow to AppWindow when closed or merging back (wParam = action, lParam = DetachedWindow*).
constexpr UINT WM_APP_DETACHED_ACTION = WM_APP + 5;
constexpr WPARAM kDetachedActionClosed = 1;
constexpr WPARAM kDetachedActionMergeTab = 2;
constexpr WPARAM kDetachedActionMergePane = 3;
// Posted by the update check's and download's threads (AppUpdate.cpp): wParam = what, lParam = its result.
constexpr UINT WM_APP_UPDATE = WM_APP + 6;
// A plugin's own window, popped out of its pane, was closed: its pane closes too. wParam is the window, gone by then.
constexpr UINT WM_APP_POPOUT_CLOSED = WM_APP + 7;
// Something for the window's thread to do for an AI agent (AgentHost.cpp).
constexpr UINT WM_APP_AGENT = WM_APP + 8;
// The registered message a second copy of Termi-nous posts to the running one, to show it before it exits.
inline constexpr const wchar_t* kShowRunningInstance = L"TermiNous.ShowRunningInstance";

constexpr UINT_PTR kTimerTabBar = 1;
constexpr UINT_PTR kTimerCursorBlink = 2;
constexpr UINT_PTR kTimerStatus = 3;
constexpr UINT_PTR kTimerUpdateCheck = 4;
constexpr UINT_PTR kTimerStopServers = 5;

// The folder Termi-nous was started in: where a session without a folder of its own starts. The process itself moves to
// Windows' system folder at start (main.cpp), as Windows looks for programs in the current folder before the PATH.
inline std::wstring& LaunchFolder() {
    static std::wstring folder;
    return folder;
}

// A program's full path, looked for on the PATH alone (not in the current folder); empty if it isn't there.
inline std::wstring FindOnPath(const wchar_t* name, const wchar_t* extension) {
    std::wstring path(32768, L'\0');
    const DWORD size = GetEnvironmentVariableW(L"PATH", path.data(), static_cast<DWORD>(path.size()));
    if (size == 0 || size >= path.size()) return {};
    path.resize(size);
    std::wstring found(32768, L'\0');
    const DWORD n = SearchPathW(path.c_str(), name, extension, static_cast<DWORD>(found.size()), found.data(), nullptr);
    if (n == 0 || n >= found.size()) return {};
    found.resize(n);
    return found;
}

inline std::wstring LastErrorMessage(DWORD err = GetLastError()) {
    wchar_t* buf = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
                   err, 0, reinterpret_cast<wchar_t*>(&buf), 0, nullptr);
    std::wstring msg = buf ? buf : L"Unknown error";
    if (buf) LocalFree(buf);
    while (!msg.empty() && (msg.back() == L'\n' || msg.back() == L'\r')) msg.pop_back();
    return msg + L" (" + std::to_wstring(err) + L")";
}

}  // namespace tn
