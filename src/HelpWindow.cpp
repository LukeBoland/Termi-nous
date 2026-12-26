#include "HelpWindow.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "../plugins/inspector/Rtf.h"
#include "Config.h"
#include "ErrorLog.h"
#include "GuardedProc.h"
#include "Utf.h"

#include <commdlg.h>  // FR_DOWN
#include <richedit.h>
#include <shellapi.h>

namespace tn {

namespace {

constexpr wchar_t kClass[] = L"TermiNousHelp";
constexpr char kSource[] = "https://github.com/LukeBoland/Termi-nous/blob/main/";

HWND g_window = nullptr, g_text = nullptr;
std::string g_file, g_section, g_markdown;
COLORREF g_back = RGB(255, 255, 255);
bool g_sizing = false;

// Nothing but a plain name, so that no plugin's id leads out of the folder.
std::filesystem::path HelpPath(const std::string& file) {
    if (file.empty() || file.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-_") != std::string::npos) return {};
    std::wstring self(32768, L'\0');
    self.resize(GetModuleFileNameW(nullptr, self.data(), static_cast<DWORD>(self.size())));
    return std::filesystem::path(self).parent_path() / L"help" / (Utf8ToWide(file) + L".md");
}

uint32_t Rgb(COLORREF c) { return (uint32_t{GetRValue(c)} << 16) | (uint32_t{GetGValue(c)} << 8) | GetBValue(c); }

std::wstring TextOf(LONG from, LONG to) {
    std::wstring text(static_cast<size_t>(std::max<LONG>(0, to - from)) + 1, L'\0');
    TEXTRANGEW range{{from, to}, text.data()};
    const LRESULT n = SendMessageW(g_text, EM_GETTEXTRANGE, 0, reinterpret_cast<LPARAM>(&range));
    text.resize(static_cast<size_t>(std::max<LRESULT>(0, n)));
    return text;
}

// The section's heading at the top of the window, and selected.
void GoToSection(const std::string& heading) {
    CHARRANGE at{0, 0};
    if (!heading.empty()) {
        // The control's own search: positions in its text aren't those in a copy of it, after a table.
        const std::wstring want = Utf8ToWide(heading);
        FINDTEXTEXW find{{0, -1}, want.c_str(), {}};
        while (SendMessageW(g_text, EM_FINDTEXTEXW, FR_DOWN | FR_MATCHCASE, reinterpret_cast<LPARAM>(&find)) >= 0) {
            const CHARRANGE found = find.chrgText;
            const std::wstring after = TextOf(found.cpMax, found.cpMax + 1);
            const bool starts = found.cpMin == 0 || TextOf(found.cpMin - 1, found.cpMin).find_first_of(L"\r\n\x07") == 0;
            if (starts && (after.empty() || after[0] == L'\r')) {  // a paragraph of its own, not a mention
                at = found;
                break;
            }
            find.chrg.cpMin = found.cpMin + 1;
        }
    }
    SendMessageW(g_text, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&at));
    POINT scrolled{};
    POINTL line{};
    SendMessageW(g_text, EM_GETSCROLLPOS, 0, reinterpret_cast<LPARAM>(&scrolled));
    SendMessageW(g_text, EM_POSFROMCHAR, reinterpret_cast<WPARAM>(&line), at.cpMin);
    POINT to{0, std::max<LONG>(0, scrolled.y + line.y - 8)};
    SendMessageW(g_text, EM_SETSCROLLPOS, 0, reinterpret_cast<LPARAM>(&to));
}

// The file laid out for the window's width and Termi-nous' theme.
void Fill() {
    const std::string theme = ReadSettingsValue("theme").asString("dark");
    const bool contrast = theme == "highContrast", light = theme == "light";
    const COLORREF text = contrast ? GetSysColor(COLOR_WINDOWTEXT) : light ? RGB(0x1F, 0x23, 0x28) : RGB(0xD6, 0xDA, 0xE1);
    const COLORREF dim = contrast ? text : light ? RGB(0x59, 0x63, 0x6E) : RGB(0x8A, 0x93, 0xA3);
    g_back = contrast ? GetSysColor(COLOR_WINDOW) : light ? RGB(255, 255, 255) : RGB(0x11, 0x14, 0x1A);
    inspect::rtf::Style style = inspect::rtf::ThemeStyle(contrast || light ? theme : "dark", Rgb(text), Rgb(dim), Rgb(g_back));
    const int dpi = static_cast<int>(std::max<UINT>(96, GetDpiForWindow(g_window)));
    RECT client{};
    GetClientRect(g_window, &client);
    const int margins = MulDiv(32, dpi, 96) + GetSystemMetricsForDpi(SM_CXVSCROLL, static_cast<UINT>(dpi));
    style.width = std::max(1440, MulDiv(static_cast<int>(client.right) - margins, 1440, dpi));

    const auto document = inspect::md::Parse(g_markdown);
    const std::string rich = inspect::rtf::FromMarkdown(document, style);
    SendMessageW(g_text, WM_SETREDRAW, FALSE, 0);
    SendMessageW(g_text, EM_SETBKGNDCOLOR, 0, static_cast<LPARAM>(g_back));
    const int margin = MulDiv(12, dpi, 96);
    SendMessageW(g_text, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(margin, margin));
    SETTEXTEX set{ST_DEFAULT, CP_UTF8};
    SendMessageW(g_text, EM_SETTEXTEX, reinterpret_cast<WPARAM>(&set), reinterpret_cast<LPARAM>(rich.c_str()));
    // The control draws at the scaling Windows started with, whatever that of the monitor it is on. After the text, which resets it.
    SendMessageW(g_text, EM_SETZOOM, static_cast<WPARAM>(dpi), static_cast<LPARAM>(GetDpiForSystem()));
    GoToSection(HelpHeading(document, g_section));
    SendMessageW(g_text, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(g_text, nullptr, TRUE);
}

// A link's address is in the field before its text, hidden: HYPERLINK "address". A file next to the help file in the
// source, such as a plugin's page in docs, isn't installed: it is opened on GitHub.
void OpenLink(const CHARRANGE& link) {
    const std::wstring text = TextOf(std::max<LONG>(0, link.cpMin - 2048), link.cpMax);
    const std::wstring field = L"HYPERLINK \"";
    const size_t start = text.rfind(field);
    if (start == std::wstring::npos) return;
    const size_t from = start + field.size();
    std::string url = WideToUtf8(text.substr(from, text.find(L'"', from) - from));
    if (url.rfind("https://", 0) != 0 && url.rfind("http://", 0) != 0) {
        if (url.find(':') != std::string::npos) return;
        const std::string up = "../../";
        if (url.rfind(up, 0) == 0) url = kSource + url.substr(up.size());
        else url = kSource + (g_file == "termi-nous" ? std::string() : "plugins/" + g_file + "/") + url;
    }
    if (reinterpret_cast<INT_PTR>(ShellExecuteW(g_window, L"open", Utf8ToWide(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <= 32)
        LogError("Windows couldn't open " + url, "");
}

LRESULT Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_SIZE:
            if (!g_text) return 0;
            MoveWindow(g_text, 0, 0, LOWORD(lParam), HIWORD(lParam), TRUE);
            if (!g_sizing && wParam != SIZE_MINIMIZED && !g_markdown.empty()) Fill();
            return 0;
        case WM_ENTERSIZEMOVE:
            g_sizing = true;
            return 0;
        case WM_EXITSIZEMOVE:
            g_sizing = false;
            Fill();
            return 0;
        case WM_DPICHANGED: {
            const RECT* r = reinterpret_cast<const RECT*>(lParam);
            SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_SETFOCUS:
            SetFocus(g_text);
            return 0;
        case WM_NOTIFY: {
            const auto* n = reinterpret_cast<const NMHDR*>(lParam);
            if (n->hwndFrom == g_text && n->code == EN_LINK) {
                const auto* link = reinterpret_cast<const ENLINK*>(lParam);
                if (link->msg == WM_LBUTTONUP) OpenLink(link->chrg);
            }
            return 0;
        }
        case WM_DESTROY:
            g_window = g_text = nullptr;
            g_markdown.clear();
            return 0;
        default: return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

// Esc closes the window, whichever message loop is running (a message box may be up).
LRESULT TextProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR) {
    if (msg == WM_KEYDOWN && wParam == VK_ESCAPE) {
        PostMessageW(GetParent(hwnd), WM_CLOSE, 0, 0);
        return 0;
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

bool Make() {
    static const HMODULE richEdit = LoadLibraryExW(L"Msftedit.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    static const ATOM registered = [] {
        WNDCLASSW wc{};
        wc.lpfnWndProc = GuardedWindowProc<Proc>;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(1));
        wc.lpszClassName = kClass;
        return RegisterClassW(&wc);
    }();
    if (!richEdit || !registered) return false;
    // On the monitor in use, and above the panel and the boxes, which are topmost.
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    const HMONITOR monitor = MonitorFromWindow(GetForegroundWindow(), MONITOR_DEFAULTTOPRIMARY);
    GetMonitorInfoW(monitor, &mi);
    g_window = CreateWindowExW(WS_EX_TOPMOST, kClass, L"", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, mi.rcWork.left, mi.rcWork.top, 100,
                               100, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!g_window) return false;
    g_text = CreateWindowExW(0, MSFTEDIT_CLASS, L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_NOHIDESEL, 0,
                             0, 10, 10, g_window, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!g_text) {
        DestroyWindow(g_window);
        return false;
    }
    SendMessageW(g_text, EM_EXLIMITTEXT, 0, 0x7FFFFFFE);
    SendMessageW(g_text, EM_SETEVENTMASK, 0, ENM_LINK);
    SetWindowSubclass(g_text, GuardedSubclassProc<TextProc>, 1, 0);
    const int dpi = static_cast<int>(GetDpiForWindow(g_window));
    const int workW = mi.rcWork.right - mi.rcWork.left, workH = mi.rcWork.bottom - mi.rcWork.top;
    const int w = std::min(MulDiv(760, dpi, 96), workW), h = std::min(MulDiv(640, dpi, 96), workH);
    SetWindowPos(g_window, nullptr, mi.rcWork.left + (workW - w) / 2, mi.rcWork.top + (workH - h) / 2, w, h,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    return true;
}

}  // namespace

bool HelpExists(const std::string& file) {
    std::error_code ec;
    const std::filesystem::path path = HelpPath(file);
    return !path.empty() && std::filesystem::is_regular_file(path, ec);
}

void ShowHelpWindow(const std::string& file, const std::string& section) {
    std::ifstream in(HelpPath(file), std::ios::binary);
    std::string markdown((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (markdown.empty() || (!g_window && !Make())) {
        const std::string what = markdown.empty() ? "The help file " + WideToUtf8(HelpPath(file).wstring()) + " couldn't be read."
                                                  : "The help window couldn't be opened.";
        LogError(what, "");
        MessageBoxW(nullptr, Utf8ToWide(what).c_str(), L"Termi-nous", MB_ICONINFORMATION | MB_TOPMOST);
        return;
    }
    g_file = file;
    g_section = section;
    g_markdown = std::move(markdown);
    std::string title = "Termi-nous Help";
    for (const auto& block : inspect::md::Parse(g_markdown).children)
        if (block.kind == inspect::md::Block::Heading) {
            title = inspect::md::PlainText(block.inlines) + " - Termi-nous";  // "SSH: help - Termi-nous"
            break;
        }
    SetWindowTextW(g_window, Utf8ToWide(title).c_str());
    ShowWindow(g_window, IsIconic(g_window) ? SW_RESTORE : SW_SHOW);
    Fill();
    SetForegroundWindow(g_window);
    SetFocus(g_text);
}

}  // namespace tn
