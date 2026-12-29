// The Output Inspector plugin: JSON, YAML, CSV, column tables and Markdown from a session, read into a panel beside
// the terminal, as a tree that opens a level at a time, a sortable table, or text (Markdown laid out as a document,
// the rest with its syntax coloured), with a filter, and copying of values, jq paths, JSON and rows.
#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <vector>

#include "../PluginKit.h"
#include "Markdown.h"
#include "Rtf.h"
#include "Structured.h"
#include "Utf.h"
#include "GuardedProc.h"

#include <commctrl.h>
#include <commdlg.h>
#include <richedit.h>
#include <shellapi.h>
#include <uxtheme.h>
#include <windowsx.h>

namespace {

using namespace tn;
using namespace tn::inspect;

constexpr wchar_t kClassName[] = L"TermiNousInspectorPanel";
constexpr float kMaxWidth = 640.0f;
constexpr UINT_PTR kFilterTimer = 1;
constexpr UINT_PTR kResizeTimer = 2;  // the text laid out again for a new width
constexpr int kMaxMatches = 2000;     // filter matches marked in the text
constexpr size_t kMaxChildrenShown = 20000;  // in one level of the tree; the rest is summed up
constexpr size_t kMaxFilteredItems = 5000;

enum : int { kIdSource = 100, kIdFormat, kIdView, kIdRefresh, kIdClose, kIdFilter, kIdTree, kIdList, kIdStatus, kIdText };
enum : UINT { kCopyValue = 1, kCopyPath, kCopyJson, kCopyRows, kCopyRowsCsv, kCopySelection, kSelectAll, kCopyHtml, kCopySource, kPretty };

enum class View { Tree, Table, Text };
const wchar_t* const kViewNames[] = {L"Tree", L"Table", L"Text"};

// Which text, as the source box lists them (the order of TN_TEXT_*).
const wchar_t* const kSources[] = {L"Automatic", L"Selection", L"Last command's output", L"Screen", L"Whole session"};
const char* const kSourceNames[] = {"", "the selection", "the last command's output", "the screen", "the whole session"};
const struct {
    const wchar_t* label;
    Format format;
} kFormats[] = {{L"Any format", Format::None}, {L"JSON", Format::Json}, {L"YAML", Format::Yaml},
                {L"CSV", Format::Delimited}, {L"Columns", Format::Columns}, {L"Markdown", Format::Markdown},
                {L"Variable dump", Format::Dump}};

HWND g_panel, g_source, g_format, g_view, g_refresh, g_close, g_filter, g_tree, g_list, g_status, g_text_;
HMODULE g_richEdit;  // msftedit.dll, for the text view
HFONT g_font;
HBRUSH g_background, g_field;
COLORREF g_text = 0, g_dim = 0, g_bg = 0, g_fieldBg = 0;
int g_width = 0;  // shown at, in device-independent pixels; 0 while hidden
bool g_classRegistered = false;

Parsed g_parsed;
int g_which = TN_TEXT_AUTO;
View g_mode = View::Tree;
size_t g_matches = 0;   // in the text view, with a filter
std::wstring g_hoverUrl;  // the link under the mouse in the text view
std::vector<size_t> g_rows;  // the table's rows shown, in order
int g_sortColumn = -1;
bool g_sortUp = true;

std::wstring W(const std::string& s) { return Utf8ToWide(s); }

COLORREF Rgb(uint32_t c) { return RGB((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF); }

float Scale() { return static_cast<float>(GetDpiForWindow(plugin::MainWindow() ? plugin::MainWindow() : GetDesktopWindow())) / 96.0f; }

int Px(float dip) { return static_cast<int>(dip * Scale() + 0.5f); }

// --- Theme and layout

void ApplyTheme() {
    const std::string theme = plugin::Host() ? plugin::Host()->Theme(plugin::Host()->host) : "dark";
    const bool contrast = theme == "highContrast", light = theme == "light";
    if (contrast) {
        g_bg = GetSysColor(COLOR_WINDOW);
        g_fieldBg = GetSysColor(COLOR_WINDOW);
        g_text = GetSysColor(COLOR_WINDOWTEXT);
        g_dim = GetSysColor(COLOR_GRAYTEXT);
    } else {
        // As the files sidebar has them.
        g_bg = Rgb(light ? 0xF3F4F6 : 0x181B22);
        g_fieldBg = Rgb(light ? 0xFFFFFF : 0x11141A);
        g_text = Rgb(light ? 0x1F2937 : 0xD6DAE1);
        g_dim = Rgb(light ? 0x6B7280 : 0x8A93A3);
    }
    if (g_background) DeleteObject(g_background);
    if (g_field) DeleteObject(g_field);
    g_background = CreateSolidBrush(g_bg);
    g_field = CreateSolidBrush(g_fieldBg);
    const bool dark = !light && !contrast;
    const wchar_t* explorer = dark ? L"DarkMode_Explorer" : L"Explorer";
    const wchar_t* fields = dark ? L"DarkMode_CFD" : nullptr;
    for (HWND combo : {g_source, g_format, g_view}) SetWindowTheme(combo, fields, nullptr);
    SetWindowTheme(g_filter, fields, nullptr);
    for (HWND button : {g_refresh, g_close}) SetWindowTheme(button, explorer, nullptr);
    SetWindowTheme(g_tree, explorer, nullptr);
    TreeView_SetBkColor(g_tree, g_fieldBg);
    TreeView_SetTextColor(g_tree, g_text);
    TreeView_SetLineColor(g_tree, g_dim);
    SetWindowTheme(g_list, explorer, nullptr);
    SetWindowTheme(ListView_GetHeader(g_list), dark ? L"DarkMode_ItemsView" : nullptr, nullptr);
    ListView_SetBkColor(g_list, g_fieldBg);
    ListView_SetTextBkColor(g_list, g_fieldBg);
    ListView_SetTextColor(g_list, g_text);
    SetWindowTheme(g_text_, explorer, nullptr);
    SendMessageW(g_text_, EM_SETBKGNDCOLOR, 0, static_cast<LPARAM>(g_fieldBg));
    if (g_panel) InvalidateRect(g_panel, nullptr, TRUE);
}

void MakeFont() {
    if (g_font) DeleteObject(g_font);
    NONCLIENTMETRICSW m{sizeof(m)};
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(m), &m, 0, static_cast<UINT>(96 * Scale()));
    g_font = CreateFontIndirectW(&m.lfMessageFont);
    for (HWND h : {g_source, g_format, g_view, g_refresh, g_close, g_filter, g_tree, g_list, g_status, g_text_})
        if (h) SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
}

void Layout() {
    if (!g_panel) return;
    RECT rc{};
    GetClientRect(g_panel, &rc);
    const int m = Px(8), gap = Px(6), h = Px(26), w = rc.right - rc.left;
    int x = m + Px(1);
    const int closeW = Px(28), refreshW = Px(64), viewW = Px(70), formatW = Px(96);
    const int sourceW = std::max(Px(80), w - x - m - closeW - refreshW - viewW - formatW - 4 * gap);
    MoveWindow(g_source, x, m, sourceW, Px(300), TRUE);
    x += sourceW + gap;
    MoveWindow(g_format, x, m, formatW, Px(300), TRUE);
    x += formatW + gap;
    MoveWindow(g_view, x, m, viewW, Px(300), TRUE);
    x += viewW + gap;
    MoveWindow(g_refresh, x, m, refreshW, h, TRUE);
    MoveWindow(g_close, w - m - closeW, m, closeW, h, TRUE);
    const int filterTop = m + h + gap;
    MoveWindow(g_filter, m + Px(1), filterTop, w - 2 * m - Px(1), Px(24), TRUE);
    const int statusH = Px(20), top = filterTop + Px(24) + gap, bottom = rc.bottom - m - statusH;
    MoveWindow(g_tree, m + Px(1), top, w - 2 * m - Px(1), std::max(0, bottom - top), TRUE);
    MoveWindow(g_list, m + Px(1), top, w - 2 * m - Px(1), std::max(0, bottom - top), TRUE);
    MoveWindow(g_text_, m + Px(1), top, w - 2 * m - Px(1), std::max(0, bottom - top), TRUE);
    MoveWindow(g_status, m + Px(1), bottom + Px(4), w - 2 * m - Px(1), statusH, TRUE);
}

// The table's header draws its text in the theme's colour (the dark theme's own is too dim to read).
LRESULT CALLBACK ListProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR) {
    if (msg == WM_NOTIFY) {
        auto* n = reinterpret_cast<NMHDR*>(lParam);
        if (n->hwndFrom == ListView_GetHeader(hwnd) && n->code == NM_CUSTOMDRAW) {
            auto* cd = reinterpret_cast<NMCUSTOMDRAW*>(lParam);
            if (cd->dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
            if (cd->dwDrawStage == CDDS_ITEMPREPAINT) {
                SetTextColor(cd->hdc, g_text);
                return CDRF_DODEFAULT;
            }
        }
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

// --- Copying

void CopyText(const std::string& text) {
    if (!OpenClipboard(g_panel)) return;
    EmptyClipboard();
    const std::wstring w = W(text);
    if (HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, (w.size() + 1) * sizeof(wchar_t))) {
        if (void* p = GlobalLock(mem)) {
            memcpy(p, w.c_str(), (w.size() + 1) * sizeof(wchar_t));
            GlobalUnlock(mem);
            if (!SetClipboardData(CF_UNICODETEXT, mem)) GlobalFree(mem);
        } else {
            GlobalFree(mem);
        }
    }
    CloseClipboard();
}

// --- The tree

const Node* NodeOf(HTREEITEM item) {
    TVITEMW tv{};
    tv.mask = TVIF_PARAM;
    tv.hItem = item;
    return item && TreeView_GetItem(g_tree, &tv) ? reinterpret_cast<const Node*>(tv.lParam) : nullptr;
}

// What a node is called under its parent: its key, or its place in an array.
std::string NameIn(const Node* parent, const Node& node) {
    if (!parent) return "";
    if (parent->kind == Node::Object) return node.key;
    return "[" + std::to_string(&node - parent->children.data()) + "]";
}

HTREEITEM AddItem(HTREEITEM parent, const Node* parentNode, const Node& node, bool canOpen) {
    const std::wstring label = W(Label(node, NameIn(parentNode, node)));
    TVINSERTSTRUCTW ins{};
    ins.hParent = parent;
    ins.hInsertAfter = TVI_LAST;
    ins.item.mask = TVIF_TEXT | TVIF_PARAM | TVIF_CHILDREN;
    ins.item.pszText = const_cast<wchar_t*>(label.c_str());
    ins.item.lParam = reinterpret_cast<LPARAM>(&node);
    ins.item.cChildren = canOpen && node.IsContainer() && !node.children.empty() ? 1 : 0;
    return TreeView_InsertItem(g_tree, &ins);
}

// Its children, put in when it is first opened.
void AddChildren(HTREEITEM item, const Node& node) {
    const size_t shown = std::min(node.children.size(), kMaxChildrenShown);
    for (size_t k = 0; k < shown; ++k) AddItem(item, &node, node.children[k], true);
    if (shown < node.children.size()) {
        const std::wstring more = L"... " + std::to_wstring(node.children.size() - shown) + L" more";
        TVINSERTSTRUCTW ins{};
        ins.hParent = item;
        ins.hInsertAfter = TVI_LAST;
        ins.item.mask = TVIF_TEXT | TVIF_PARAM;
        ins.item.pszText = const_cast<wchar_t*>(more.c_str());
        ins.item.lParam = 0;
        TreeView_InsertItem(g_tree, &ins);
    }
}

// With a filter: the nodes that match and what holds them, opened. Returns whether anything under `node` matched.
bool AddMatching(HTREEITEM parent, const Node* parentNode, const Node& node, const std::string& filter, size_t& budget) {
    if (budget == 0) return false;
    const bool self = Contains(Label(node, NameIn(parentNode, node)), filter);
    std::vector<const Node*> matching;
    std::function<bool(const Node&)> any = [&](const Node& n) {
        if (Contains(Label(n, n.key), filter)) return true;
        return std::any_of(n.children.begin(), n.children.end(), [&](const Node& c) { return any(c); });
    };
    for (const Node& c : node.children)
        if (any(c) || Contains(NameIn(&node, c), filter)) matching.push_back(&c);
    if (!self && matching.empty()) return false;
    --budget;
    HTREEITEM item = AddItem(parent, parentNode, node, true);
    for (const Node* c : matching) AddMatching(item, &node, *c, filter, budget);
    if (!matching.empty()) TreeView_Expand(g_tree, item, TVE_EXPAND);
    return true;
}

std::string PathOf(HTREEITEM item) {
    std::vector<HTREEITEM> chain;
    for (HTREEITEM i = item; i; i = TreeView_GetParent(g_tree, i)) chain.push_back(i);
    std::string path;
    const Node* parent = g_parsed.tree.IsContainer() ? &g_parsed.tree : nullptr;
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        const Node* node = NodeOf(*it);
        if (!node) break;
        if (parent && node != parent) path += PathStep(*parent, static_cast<size_t>(node - parent->children.data()));
        parent = node;
    }
    return path.empty() ? "." : path;
}

void FillTree() {
    SendMessageW(g_tree, WM_SETREDRAW, FALSE, 0);
    TreeView_DeleteAllItems(g_tree);
    const Node& root = g_parsed.tree;
    const std::string filter = WideToUtf8([] {
        wchar_t buf[512] = {};
        GetWindowTextW(g_filter, buf, 512);
        return std::wstring(buf);
    }());
    if (!filter.empty()) {
        size_t budget = kMaxFilteredItems;
        if (root.IsContainer())
            for (const Node& c : root.children) AddMatching(TVI_ROOT, &root, c, filter, budget);
        else
            AddMatching(TVI_ROOT, nullptr, root, filter, budget);
    } else if (root.IsContainer()) {
        AddChildren(TVI_ROOT, root);
        // The first level opened, when there isn't much of it.
        if (root.children.size() <= 30)
            for (HTREEITEM i = TreeView_GetRoot(g_tree); i; i = TreeView_GetNextSibling(g_tree, i))
                TreeView_Expand(g_tree, i, TVE_EXPAND);
    } else {
        AddItem(TVI_ROOT, nullptr, root, false);
    }
    TreeView_SelectItem(g_tree, TreeView_GetRoot(g_tree));
    SendMessageW(g_tree, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(g_tree, nullptr, TRUE);
}

// --- The table

std::string FilterText() {
    wchar_t buf[512] = {};
    GetWindowTextW(g_filter, buf, 512);
    return WideToUtf8(buf);
}

void FillTable() {
    const Table& t = g_parsed.table;
    SendMessageW(g_list, WM_SETREDRAW, FALSE, 0);
    while (ListView_DeleteColumn(g_list, 0)) {
    }
    HDC dc = GetDC(g_list);
    HGDIOBJ old = SelectObject(dc, g_font);
    for (size_t c = 0; c < t.header.size(); ++c) {
        // Wide enough for the header and the first rows, within reason.
        auto measure = [&](const std::string& s) {
            const std::wstring w = W(s.substr(0, 80));
            SIZE size{};
            GetTextExtentPoint32W(dc, w.c_str(), static_cast<int>(w.size()), &size);
            return size.cx;
        };
        LONG width = measure(t.header[c]) + Px(24);
        for (size_t r = 0; r < t.rows.size() && r < 100; ++r) width = std::max(width, measure(t.rows[r][c]) + Px(16));
        const std::wstring name = W(t.header[c]);
        LVCOLUMNW col{};
        col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
        col.pszText = const_cast<wchar_t*>(name.c_str());
        col.cx = std::clamp<int>(width, Px(48), Px(320));
        col.iSubItem = static_cast<int>(c);
        ListView_InsertColumn(g_list, static_cast<int>(c), &col);
    }
    SelectObject(dc, old);
    ReleaseDC(g_list, dc);
    const std::string filter = FilterText();
    g_rows.clear();
    for (size_t r = 0; r < t.rows.size(); ++r)
        if (filter.empty() || std::any_of(t.rows[r].begin(), t.rows[r].end(), [&](const std::string& cell) { return Contains(cell, filter); }))
            g_rows.push_back(r);
    if (g_sortColumn >= 0 && static_cast<size_t>(g_sortColumn) < t.header.size()) {
        const size_t c = static_cast<size_t>(g_sortColumn);
        std::stable_sort(g_rows.begin(), g_rows.end(), [&](size_t a, size_t b) {
            const int cmp = CompareCells(t.rows[a][c], t.rows[b][c]);
            return g_sortUp ? cmp < 0 : cmp > 0;
        });
    }
    ListView_SetItemCountEx(g_list, static_cast<int>(g_rows.size()), LVSICF_NOINVALIDATEALL);
    SendMessageW(g_list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(g_list, nullptr, TRUE);
}

std::string RowsText(char delimiter) {
    std::string out;
    const Table& t = g_parsed.table;
    for (int i = ListView_GetNextItem(g_list, -1, LVNI_SELECTED); i >= 0; i = ListView_GetNextItem(g_list, i, LVNI_SELECTED)) {
        if (static_cast<size_t>(i) >= g_rows.size()) break;
        const auto& row = t.rows[g_rows[static_cast<size_t>(i)]];
        for (size_t c = 0; c < row.size(); ++c) {
            if (c) out += delimiter;
            const std::string& cell = row[c];
            const bool quote = delimiter == ',' && cell.find_first_of(",\"\r\n") != std::string::npos;
            if (!quote) {
                out += cell;
                continue;
            }
            out += '"';
            for (char ch : cell) out += ch == '"' ? std::string("\"\"") : std::string(1, ch);
            out += '"';
        }
        out += "\r\n";
    }
    return out;
}

// --- The text

std::string CodeLanguage() {
    switch (g_parsed.format) {
        case Format::Json:
        case Format::JsonLines: return "json";
        case Format::Yaml: return "yaml";
        case Format::Delimited: return g_parsed.delimiter == '\t' ? "tsv" : g_parsed.delimiter == ',' ? "csv" : "";
        case Format::Dump: return g_parsed.language;
        default: return "";
    }
}

// Cascadia Mono where Windows has it (Windows 11, or Windows Terminal installed), else Consolas.
std::string MonoFont() {
    static std::string font = [] {
        LOGFONTW lf{};
        lf.lfCharSet = DEFAULT_CHARSET;
        wcscpy_s(lf.lfFaceName, L"Cascadia Mono");
        bool found = false;
        HDC dc = GetDC(nullptr);
        EnumFontFamiliesExW(dc, &lf, [](const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM p) -> int {
            *reinterpret_cast<bool*>(p) = true;
            return 0;
        }, reinterpret_cast<LPARAM>(&found), 0);
        ReleaseDC(nullptr, dc);
        return std::string(found ? "Cascadia Mono" : "Consolas");
    }();
    return font;
}

uint32_t ToRgb(COLORREF c) { return (static_cast<uint32_t>(GetRValue(c)) << 16) | (static_cast<uint32_t>(GetGValue(c)) << 8) | GetBValue(c); }

std::string ThemeName() {
    const std::string theme = plugin::Host() ? plugin::Host()->Theme(plugin::Host()->host) : "dark";
    return theme == "light" || theme == "highContrast" ? theme : "dark";
}

rtf::Style TextStyle() {
    rtf::Style s = rtf::ThemeStyle(ThemeName(), ToRgb(g_text), ToRgb(g_dim), ToRgb(g_fieldBg));
    s.mono = MonoFont();
    const UINT dpi = std::max<UINT>(96, GetDpiForWindow(g_panel));
    LOGFONTW lf{};
    if (g_font && GetObjectW(g_font, sizeof(lf), &lf)) {
        const double points = std::abs(static_cast<double>(lf.lfHeight)) * 72.0 / dpi;
        s.size = std::clamp(static_cast<int>(std::lround(points * 2)) + 1, 18, 32);
    }
    RECT rc{};
    GetClientRect(g_text_, &rc);
    // Room for the vertical scroll bar whether it shows now or not, so text laid out while it was away (the text
    // short, or being replaced) doesn't come out wider than the box once it's back, with a horizontal bar under it.
    SCROLLBARINFO bar{sizeof(bar)};
    const bool barShown = GetScrollBarInfo(g_text_, OBJID_VSCROLL, &bar) && !(bar.rgstate[0] & STATE_SYSTEM_INVISIBLE);
    const int scrollBar = barShown ? 0 : GetSystemMetricsForDpi(SM_CXVSCROLL, dpi);
    s.width = std::max(1440, static_cast<int>(static_cast<long long>(rc.right - rc.left - scrollBar - Px(28)) * 1440 / static_cast<int>(dpi)));
    return s;
}

// The filter's matches marked, and the first scrolled to.
void MarkMatches() {
    g_matches = 0;
    const std::wstring filter = W(FilterText());
    if (filter.empty()) return;
    const std::string theme = ThemeName();
    CHARFORMAT2W cf{};
    cf.cbSize = sizeof(cf);
    cf.dwMask = CFM_BACKCOLOR;
    cf.crBackColor = theme == "highContrast" ? GetSysColor(COLOR_HIGHLIGHT) : theme == "light" ? RGB(0xFF, 0xE5, 0x8F) : RGB(0x6B, 0x55, 0x12);
    FINDTEXTEXW find{};
    find.chrg.cpMin = 0;
    find.chrg.cpMax = -1;
    find.lpstrText = filter.c_str();
    LONG first = -1;
    while (g_matches < static_cast<size_t>(kMaxMatches)) {
        const LRESULT at = SendMessageW(g_text_, EM_FINDTEXTEXW, FR_DOWN, reinterpret_cast<LPARAM>(&find));
        if (at < 0 || find.chrgText.cpMax <= find.chrg.cpMin) break;
        SendMessageW(g_text_, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&find.chrgText));
        SendMessageW(g_text_, EM_SETCHARFORMAT, SCF_SELECTION, reinterpret_cast<LPARAM>(&cf));
        if (first < 0) first = find.chrgText.cpMin;
        ++g_matches;
        find.chrg.cpMin = find.chrgText.cpMax;
    }
    CHARRANGE caret{std::max<LONG>(first, 0), std::max<LONG>(first, 0)};
    SendMessageW(g_text_, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&caret));
    if (first >= 0) SendMessageW(g_text_, EM_SCROLLCARET, 0, 0);  // the first match in view, even without the focus
}

bool g_pretty = false;  // the text view's Pretty-print, for JSON and variable dumps; kept while Termi-nous runs

void FillText() {
    const rtf::Style style = TextStyle();
    const std::string pretty = g_pretty ? Pretty(g_parsed) : std::string();
    const std::string text = g_parsed.format == Format::Markdown ? rtf::FromMarkdown(md::Parse(g_parsed.source), style)
                                                                  : rtf::FromCode(pretty.empty() ? g_parsed.source : pretty, CodeLanguage(), style);
    const LRESULT firstLine = SendMessageW(g_text_, EM_GETFIRSTVISIBLELINE, 0, 0);
    SendMessageW(g_text_, WM_SETREDRAW, FALSE, 0);
    // Markdown wraps to the panel; code keeps its lines, with a scroll bar across.
    SendMessageW(g_text_, EM_SETTARGETDEVICE, 0, g_parsed.format == Format::Markdown ? 0 : 1);
    SETTEXTEX set{ST_DEFAULT, CP_UTF8};
    SendMessageW(g_text_, EM_SETTEXTEX, reinterpret_cast<WPARAM>(&set), reinterpret_cast<LPARAM>(text.c_str()));
    // The control draws at the scaling Windows started with, whatever that of the monitor it is on. After the text, which resets it.
    SendMessageW(g_text_, EM_SETZOOM, std::max<UINT>(96, GetDpiForWindow(g_panel)), static_cast<LPARAM>(GetDpiForSystem()));
    MarkMatches();
    if (!g_matches) {
        CHARRANGE top{0, 0};
        SendMessageW(g_text_, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&top));
    }
    SendMessageW(g_text_, WM_SETREDRAW, TRUE, 0);
    if (g_matches) SendMessageW(g_text_, EM_SCROLLCARET, 0, 0);
    else if (firstLine > 0) SendMessageW(g_text_, EM_LINESCROLL, 0, firstLine);
    InvalidateRect(g_text_, nullptr, TRUE);
}

// A link's address: the field instruction (HYPERLINK "address") the control keeps, hidden, before the link's text.
std::wstring LinkAt(const CHARRANGE& range) {
    const LONG from = std::max<LONG>(0, range.cpMin - 4096);
    std::wstring buf(static_cast<size_t>(range.cpMax - from) + 1, L'\0');
    TEXTRANGEW tr{};
    tr.chrg.cpMin = from;
    tr.chrg.cpMax = range.cpMax;
    tr.lpstrText = buf.data();
    SendMessageW(g_text_, EM_GETTEXTRANGE, 0, reinterpret_cast<LPARAM>(&tr));
    buf.resize(wcslen(buf.c_str()));
    // Only one that ends just before the link, or begins it: elsewhere it is text, which anything can have printed.
    const size_t link = std::min(static_cast<size_t>(range.cpMin - from), buf.size());
    std::wstring url;
    for (const size_t at : {link ? buf.rfind(L"HYPERLINK \"", link - 1) : std::wstring::npos, link}) {
        if (at == std::wstring::npos || buf.compare(at, 11, L"HYPERLINK \"") != 0) continue;
        const size_t start = at + 11, end = buf.find(L'"', start);
        if (end == std::wstring::npos || (at < link && buf.find_first_not_of(L' ', end + 1) < link)) continue;
        url = buf.substr(start, end - start);
        break;
    }
    if (url.empty()) url = buf.substr(link);
    while (!url.empty() && (url.back() == L' ' || url.back() == L'\r' || url.back() == L'\n')) url.pop_back();
    return url;
}

bool StartsWithNoCase(const std::wstring& s, const wchar_t* prefix) {
    const size_t n = wcslen(prefix);
    return s.size() >= n && _wcsnicmp(s.c_str(), prefix, n) == 0;
}

void OpenLink(const std::wstring& url) {
    // Only web and mail links: the text is the session's output, from anywhere.
    if (!StartsWithNoCase(url, L"http://") && !StartsWithNoCase(url, L"https://") && !StartsWithNoCase(url, L"mailto:")) {
        plugin::HelpBanner("Only http, https and mailto links are opened from the inspector.", 4000, HelpAt{"What it reads, and what it doesn't"});
        return;
    }
    ShellExecuteW(g_panel, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

// Tab and Esc go to the panel (to the next control, and to close it), not into the text.
LRESULT CALLBACK TextProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR) {
    if (msg == WM_GETDLGCODE) return DefSubclassProc(hwnd, msg, wParam, lParam) & ~static_cast<LRESULT>(DLGC_WANTTAB | DLGC_WANTALLKEYS);
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

// --- Showing it

void ShowStatus() {
    std::string s;
    if (g_parsed.format == Format::None) {
        s = "Nothing in " + std::string(kSourceNames[g_which]) + " reads as JSON, YAML, CSV, columns, Markdown or a variable dump.";
    } else {
        s = FormatName(g_parsed.format);
        if (g_parsed.format == Format::Dump)
            s += g_parsed.language == "python" ? " (Python)" : g_parsed.language == "js" ? " (JavaScript)" : " (PHP)";
        if (g_mode == View::Text) {
            if (!FilterText().empty())
                s += ": " + (g_matches >= static_cast<size_t>(kMaxMatches) ? std::string("over ") + std::to_string(kMaxMatches) : std::to_string(g_matches)) +
                     (g_matches == 1 ? " match" : " matches");
            if (!g_hoverUrl.empty()) {
                SetWindowTextW(g_status, g_hoverUrl.c_str());
                return;
            }
        } else if (g_mode == View::Table) {
            if (!g_parsed.tablePath.empty()) s += " " + g_parsed.tablePath;
            const size_t rows = g_parsed.table.rows.size(), cols = g_parsed.table.header.size();
            s += ": " + std::to_string(rows) + (rows == 1 ? " row, " : " rows, ") + std::to_string(cols) + (cols == 1 ? " column" : " columns");
            if (g_rows.size() != g_parsed.table.rows.size()) s += " (" + std::to_string(g_rows.size()) + " shown)";
        } else if (g_parsed.tree.IsContainer()) {
            const size_t n = g_parsed.tree.children.size();
            s += ": " + std::to_string(n) + (g_parsed.tree.kind == Node::Object ? (n == 1 ? " key" : " keys") : (n == 1 ? " item" : " items"));
        }
        s += ", from " + std::string(kSourceNames[g_which]);
        if (!g_parsed.fence.empty()) s += " (inside a " + g_parsed.fence + " code block)";
        if (g_parsed.skippedBefore + g_parsed.skippedAfter) s += " (other text around it left out)";
    }
    SetWindowTextW(g_status, W(s).c_str());
}

std::vector<View> Views() {
    std::vector<View> views;
    const Format f = g_parsed.format;
    if (f == Format::None) return views;
    if (f == Format::Json || f == Format::JsonLines || f == Format::Yaml || f == Format::Markdown) views.push_back(View::Tree);
    if (g_parsed.hasTable) views.push_back(View::Table);
    views.push_back(View::Text);
    return views;
}

void ShowView() {
    const bool any = g_parsed.format != Format::None;
    const std::vector<View> views = Views();
    if (!views.empty() && std::find(views.begin(), views.end(), g_mode) == views.end()) g_mode = views.front();
    SendMessageW(g_view, CB_RESETCONTENT, 0, 0);
    for (View v : views) SendMessageW(g_view, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(kViewNames[static_cast<int>(v)]));
    const auto at = std::find(views.begin(), views.end(), g_mode);
    SendMessageW(g_view, CB_SETCURSEL, at == views.end() ? static_cast<WPARAM>(-1) : static_cast<WPARAM>(at - views.begin()), 0);
    EnableWindow(g_view, views.size() > 1);
    g_hoverUrl.clear();
    if (any) {
        if (g_mode == View::Table) FillTable();
        else if (g_mode == View::Text) FillText();
        else FillTree();
    }
    ShowWindow(g_tree, any && g_mode == View::Tree ? SW_SHOW : SW_HIDE);
    ShowWindow(g_list, any && g_mode == View::Table ? SW_SHOW : SW_HIDE);
    ShowWindow(g_text_, any && g_mode == View::Text ? SW_SHOW : SW_HIDE);
    ShowStatus();
}

HWND ViewWindow() { return g_mode == View::Table ? g_list : g_mode == View::Text ? g_text_ : g_tree; }

struct Got {
    std::string text;
    int which = 0;
};

bool Read(int what, Got& got) {
    return plugin::Host()->GetSessionText(plugin::Host()->host, what, &got, [](void* c, const char* text, size_t size, int which) {
        auto* g = static_cast<Got*>(c);
        g->text.assign(text, size);
        g->which = which;
    }) != 0;
}

// Reads the text chosen and works out what it is.
void Refresh(bool newText) {
    const int what = static_cast<int>(SendMessageW(g_source, CB_GETCURSEL, 0, 0));
    const Format forced = kFormats[std::max<LRESULT>(0, SendMessageW(g_format, CB_GETCURSEL, 0, 0))].format;
    TreeView_DeleteAllItems(g_tree);
    ListView_SetItemCountEx(g_list, 0, 0);
    Got got;
    g_parsed = Parsed();
    g_which = what;
    if (Read(what, got)) {
        g_which = got.which;
        g_parsed = Detect(got.text, forced);
        // Nothing on the screen: perhaps further up.
        if (g_parsed.format == Format::None && what == TN_TEXT_AUTO && got.which == TN_TEXT_SCREEN && Read(TN_TEXT_ALL, got)) {
            Parsed all = Detect(got.text, forced);
            if (all.format != Format::None) {
                g_parsed = std::move(all);
                g_which = TN_TEXT_ALL;
            }
        }
    } else if (what != TN_TEXT_AUTO) {
        g_which = what;
    } else {
        g_which = TN_TEXT_SCREEN;
    }
    if (newText) {
        g_sortColumn = -1;
        const Format f = g_parsed.format;
        g_mode = f == Format::Markdown ? View::Text
                 : f == Format::Json || f == Format::JsonLines || f == Format::Yaml ? View::Tree
                                                                                       : View::Table;
    }
    ShowView();
}

void Place(bool show) {
    int width = 0;
    if (show) {
        RECT rc{};
        GetClientRect(plugin::MainWindow(), &rc);
        width = static_cast<int>(std::min(kMaxWidth, static_cast<float>(rc.right - rc.left) / Scale() * 0.45f));
    }
    if (width == g_width) return;
    g_width = width;
    plugin::Host()->SetSidePanel(plugin::Host()->host, "inspector", width ? g_panel : nullptr, width);
    if (!width) ShowWindow(g_panel, SW_HIDE);
}

void Close() {
    Place(false);
    if (plugin::MainWindow()) SetFocus(plugin::MainWindow());
}

void ShowMenu(bool table, POINT at) {
    HMENU menu = CreatePopupMenu();
    if (table) {
        AppendMenuW(menu, MF_STRING, kCopyRows, L"Copy rows\tCtrl+C");
        AppendMenuW(menu, MF_STRING, kCopyRowsCsv, L"Copy rows as CSV");
    } else {
        AppendMenuW(menu, MF_STRING, kCopyValue, L"Copy value\tCtrl+C");
        AppendMenuW(menu, MF_STRING, kCopyPath, L"Copy path (jq)");
        AppendMenuW(menu, MF_STRING, kCopyJson, L"Copy as JSON");
    }
    const UINT chosen = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, at.x, at.y, 0, g_panel, nullptr);
    DestroyMenu(menu);
    const Node* node = NodeOf(TreeView_GetSelection(g_tree));
    switch (chosen) {
        case kCopyValue: if (node) CopyText(ValueText(*node)); break;
        case kCopyPath: if (node) CopyText(PathOf(TreeView_GetSelection(g_tree))); break;
        case kCopyJson: if (node) CopyText(ToJson(*node, 2)); break;
        case kCopyRows: CopyText(RowsText('\t')); break;
        case kCopyRowsCsv: CopyText(RowsText(',')); break;
        default: break;
    }
}

void ShowTextMenu(POINT at) {
    CHARRANGE sel{};
    SendMessageW(g_text_, EM_EXGETSEL, 0, reinterpret_cast<LPARAM>(&sel));
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING | (sel.cpMax > sel.cpMin ? 0 : MF_GRAYED), kCopySelection, L"Copy\tCtrl+C");
    AppendMenuW(menu, MF_STRING, kSelectAll, L"Select all\tCtrl+A");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    if (g_parsed.format == Format::Markdown) AppendMenuW(menu, MF_STRING, kCopyHtml, L"Copy as HTML");
    AppendMenuW(menu, MF_STRING, kCopySource, g_parsed.format == Format::Markdown ? L"Copy Markdown" : L"Copy all text");
    if (g_parsed.format == Format::Json || g_parsed.format == Format::JsonLines || g_parsed.format == Format::Dump) {
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING | (g_pretty ? MF_CHECKED : 0), kPretty, L"Pretty-print");
    }
    const UINT chosen = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, at.x, at.y, 0, g_panel, nullptr);
    DestroyMenu(menu);
    switch (chosen) {
        case kCopySelection: SendMessageW(g_text_, WM_COPY, 0, 0); break;
        case kSelectAll: {
            CHARRANGE all{0, -1};
            SendMessageW(g_text_, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&all));
            break;
        }
        case kCopyHtml: CopyText(md::ToHtml(md::Parse(g_parsed.source))); break;
        case kCopySource: CopyText(g_parsed.source); break;
        case kPretty:
            g_pretty = !g_pretty;
            FillText();
            break;
        default: break;
    }
}

LRESULT OnNotify(NMHDR* n) {
    if (n->hwndFrom == g_text_ && n->code == EN_LINK) {
        const auto* link = reinterpret_cast<ENLINK*>(n);
        if (link->msg == WM_LBUTTONUP) {
            OpenLink(LinkAt(link->chrg));
            return 1;
        }
        if (link->msg == WM_MOUSEMOVE) {
            const std::wstring url = LinkAt(link->chrg);
            if (url != g_hoverUrl) {
                g_hoverUrl = url;
                ShowStatus();
            }
        }
        return 0;
    }
    if (n->hwndFrom == g_tree) {
        if (n->code == TVN_ITEMEXPANDINGW) {
            auto* e = reinterpret_cast<NMTREEVIEWW*>(n);
            const Node* node = reinterpret_cast<const Node*>(e->itemNew.lParam);
            if (e->action == TVE_EXPAND && node && !TreeView_GetChild(g_tree, e->itemNew.hItem)) AddChildren(e->itemNew.hItem, *node);
        } else if (n->code == TVN_KEYDOWN) {
            const auto* k = reinterpret_cast<NMTVKEYDOWN*>(n);
            if (k->wVKey == 'C' && (GetKeyState(VK_CONTROL) & 0x8000))
                if (const Node* node = NodeOf(TreeView_GetSelection(g_tree))) CopyText(ValueText(*node));
        } else if (n->code == NM_RCLICK) {
            POINT at{};
            GetCursorPos(&at);
            TVHITTESTINFO hit{};
            hit.pt = at;
            ScreenToClient(g_tree, &hit.pt);
            if (HTREEITEM item = TreeView_HitTest(g_tree, &hit)) TreeView_SelectItem(g_tree, item);
            ShowMenu(false, at);
            return 1;
        }
    } else if (n->hwndFrom == g_list) {
        if (n->code == LVN_GETDISPINFOW) {
            auto* d = reinterpret_cast<NMLVDISPINFOW*>(n);
            const size_t row = static_cast<size_t>(d->item.iItem), col = static_cast<size_t>(d->item.iSubItem);
            if ((d->item.mask & LVIF_TEXT) && row < g_rows.size() && d->item.cchTextMax > 0) {
                const auto& cells = g_parsed.table.rows[g_rows[row]];
                std::wstring w = col < cells.size() ? W(cells[col].substr(0, 1000)) : std::wstring();
                std::replace(w.begin(), w.end(), L'\n', L' ');
                std::replace(w.begin(), w.end(), L'\r', L' ');
                wcsncpy_s(d->item.pszText, static_cast<size_t>(d->item.cchTextMax), w.c_str(), _TRUNCATE);
            }
        } else if (n->code == LVN_COLUMNCLICK) {
            const int col = reinterpret_cast<NMLISTVIEW*>(n)->iSubItem;
            g_sortUp = col == g_sortColumn ? !g_sortUp : true;
            g_sortColumn = col;
            FillTable();
        } else if (n->code == LVN_KEYDOWN) {
            const auto* k = reinterpret_cast<NMLVKEYDOWN*>(n);
            if (k->wVKey == 'C' && (GetKeyState(VK_CONTROL) & 0x8000)) CopyText(RowsText('\t'));
            if (k->wVKey == 'A' && (GetKeyState(VK_CONTROL) & 0x8000)) ListView_SetItemState(g_list, -1, LVIS_SELECTED, LVIS_SELECTED);
        } else if (n->code == NM_RCLICK) {
            POINT at{};
            GetCursorPos(&at);
            ShowMenu(true, at);
            return 1;
        }
    }
    return 0;
}

LRESULT CALLBACK PanelProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_SIZE:
            Layout();
            if (g_mode == View::Text && IsWindowVisible(g_text_)) SetTimer(hwnd, kResizeTimer, 150, nullptr);
            return 0;
        case WM_CONTEXTMENU:
            if (reinterpret_cast<HWND>(wParam) == g_text_) {
                POINT at{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
                if (at.x == -1 && at.y == -1) {  // from the keyboard: at the caret, or the text's corner if it's out of view
                    CHARRANGE sel{};
                    SendMessageW(g_text_, EM_EXGETSEL, 0, reinterpret_cast<LPARAM>(&sel));
                    POINTL caret{};
                    SendMessageW(g_text_, EM_POSFROMCHAR, reinterpret_cast<WPARAM>(&caret), sel.cpMax);
                    RECT client{};
                    GetClientRect(g_text_, &client);
                    at = {caret.x, caret.y + 16};
                    if (!PtInRect(&client, at)) at = {8, 8};
                    ClientToScreen(g_text_, &at);
                }
                ShowTextMenu(at);
                return 0;
            }
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        case WM_SETCURSOR:
            // Off a link in the text: its address no longer shown.
            if (!g_hoverUrl.empty() && reinterpret_cast<HWND>(wParam) != g_text_) {
                g_hoverUrl.clear();
                ShowStatus();
            }
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        case WM_ERASEBKGND: {
            RECT rc{};
            GetClientRect(hwnd, &rc);
            FillRect(reinterpret_cast<HDC>(wParam), &rc, g_background);
            RECT edge{rc.left, rc.top, rc.left + 1, rc.bottom};
            HBRUSH line = CreateSolidBrush(g_dim);
            FillRect(reinterpret_cast<HDC>(wParam), &edge, line);
            DeleteObject(line);
            return 1;
        }
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX: {
            HDC dc = reinterpret_cast<HDC>(wParam);
            const bool status = reinterpret_cast<HWND>(lParam) == g_status;
            SetTextColor(dc, status ? g_dim : g_text);
            SetBkColor(dc, status ? g_bg : g_fieldBg);
            return reinterpret_cast<LRESULT>(status ? g_background : g_field);
        }
        case WM_NOTIFY: return OnNotify(reinterpret_cast<NMHDR*>(lParam));
        case WM_COMMAND: {
            const int id = LOWORD(wParam), code = HIWORD(wParam);
            if (id == IDCANCEL || id == kIdClose) Close();
            else if (id == kIdRefresh) Refresh(true);
            else if ((id == kIdSource || id == kIdFormat) && code == CBN_SELCHANGE) Refresh(true);
            else if (id == kIdView && code == CBN_SELCHANGE) {
                const std::vector<View> views = Views();
                const LRESULT sel = SendMessageW(g_view, CB_GETCURSEL, 0, 0);
                if (sel >= 0 && static_cast<size_t>(sel) < views.size()) g_mode = views[static_cast<size_t>(sel)];
                ShowView();
            } else if (id == kIdFilter && code == EN_CHANGE) SetTimer(hwnd, kFilterTimer, 200, nullptr);
            return 0;
        }
        case WM_TIMER:
            if (wParam == kFilterTimer) {
                KillTimer(hwnd, kFilterTimer);
                ShowView();
            } else if (wParam == kResizeTimer) {
                KillTimer(hwnd, kResizeTimer);
                if (g_mode == View::Text && g_parsed.format != Format::None) FillText();
            }
            return 0;
        case WM_MOUSEWHEEL: {
            // Sent on by the terminal while the pointer is over the panel: to the list under it.
            POINT at{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ScreenToClient(hwnd, &at);
            HWND child = ChildWindowFromPointEx(hwnd, at, CWP_SKIPINVISIBLE);
            if (child && child != hwnd) return SendMessageW(child, msg, wParam, lParam);
            return 0;
        }
        case WM_DPICHANGED_AFTERPARENT:
            MakeFont();
            Layout();
            return 0;
        default: return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

HWND Make(const wchar_t* cls, const wchar_t* text, DWORD style, int id, DWORD exStyle = 0) {
    return CreateWindowExW(exStyle, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, g_panel,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), plugin::Module(), nullptr);
}

bool MakePanel() {
    if (g_panel) return true;
    if (!g_classRegistered) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = GuardedWindowProc<PanelProc>;
        wc.hInstance = plugin::Module();
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = kClassName;
        g_classRegistered = RegisterClassW(&wc) != 0;
    }
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_TREEVIEW_CLASSES | ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);
    g_panel = CreateWindowExW(WS_EX_CONTROLPARENT, kClassName, L"Output Inspector", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                              0, 0, 0, 0, plugin::MainWindow(), nullptr, plugin::Module(), nullptr);
    if (!g_panel) return false;
    g_source = Make(WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, kIdSource);
    for (const wchar_t* s : kSources) SendMessageW(g_source, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s));
    SendMessageW(g_source, CB_SETCURSEL, 0, 0);
    g_format = Make(WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_TABSTOP, kIdFormat);
    for (const auto& f : kFormats) SendMessageW(g_format, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(f.label));
    SendMessageW(g_format, CB_SETCURSEL, 0, 0);
    g_view = Make(WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_TABSTOP, kIdView);
    g_refresh = Make(WC_BUTTONW, L"&Refresh", BS_PUSHBUTTON | WS_TABSTOP, kIdRefresh);
    g_close = Make(WC_BUTTONW, L"✕", BS_PUSHBUTTON | WS_TABSTOP, kIdClose);
    g_filter = Make(WC_EDITW, L"", ES_AUTOHSCROLL | WS_TABSTOP, kIdFilter, WS_EX_CLIENTEDGE);
    SendMessageW(g_filter, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Filter"));
    g_tree = Make(WC_TREEVIEWW, L"", TVS_HASBUTTONS | TVS_HASLINES | TVS_LINESATROOT | TVS_SHOWSELALWAYS | WS_TABSTOP, kIdTree);
    TreeView_SetExtendedStyle(g_tree, TVS_EX_DOUBLEBUFFER, TVS_EX_DOUBLEBUFFER);
    g_list = Make(WC_LISTVIEWW, L"", LVS_REPORT | LVS_OWNERDATA | LVS_SHOWSELALWAYS | WS_TABSTOP, kIdList);
    ListView_SetExtendedListViewStyle(g_list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_HEADERDRAGDROP);
    SetWindowSubclass(g_list, GuardedSubclassProc<ListProc>, 1, 0);
    g_status = Make(WC_STATICW, L"", SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, kIdStatus);
    if (!g_richEdit) g_richEdit = LoadLibraryExW(L"msftedit.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    g_text_ = Make(MSFTEDIT_CLASS, L"", ES_MULTILINE | ES_READONLY | ES_NOHIDESEL | WS_VSCROLL | WS_HSCROLL | ES_AUTOHSCROLL | WS_TABSTOP, kIdText);
    if (g_text_) {
        SendMessageW(g_text_, EM_SETTEXTMODE, TM_RICHTEXT | TM_MULTILEVELUNDO | TM_MULTICODEPAGE, 0);
        SendMessageW(g_text_, EM_EXLIMITTEXT, 0, 0x7FFFFFFE);
        SendMessageW(g_text_, EM_SETEVENTMASK, 0, ENM_LINK);
        SendMessageW(g_text_, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(Px(6), Px(6)));
        SetWindowSubclass(g_text_, GuardedSubclassProc<TextProc>, 1, 0);
        ShowWindow(g_text_, SW_HIDE);
    }
    ShowWindow(g_list, SW_HIDE);
    MakeFont();
    ApplyTheme();
    plugin::Host()->AddDialog(plugin::Host()->host, g_panel);  // Tab, and Esc to close
    return true;
}

void Inspect() {
    if (!MakePanel()) return;
    if (!plugin::Host()->GetActiveSession(plugin::Host()->host, nullptr, [](void*, const TnActiveSession*) {})) {
        plugin::HelpBanner("There is no session to inspect.", 4000, kHelpTrouble);
        return;
    }
    SendMessageW(g_source, CB_SETCURSEL, TN_TEXT_AUTO, 0);
    SetWindowTextW(g_filter, L"");
    KillTimer(g_panel, kFilterTimer);
    Refresh(true);
    Place(true);
    Layout();
    SetFocus(ViewWindow());
}

// --- The plugin

int Load(const TnHostApi* host, char*, size_t) {
    plugin::Host() = host;
    return 1;
}

void Unload() {
    if (g_panel) {
        if (g_width) plugin::Host()->SetSidePanel(plugin::Host()->host, "inspector", nullptr, 0);
        plugin::Host()->RemoveDialog(plugin::Host()->host, g_panel);
        RemoveWindowSubclass(g_list, GuardedSubclassProc<ListProc>, 1);
        if (g_text_) RemoveWindowSubclass(g_text_, GuardedSubclassProc<TextProc>, 1);
        DestroyWindow(g_panel);
    }
    g_panel = g_source = g_format = g_view = g_refresh = g_close = g_filter = g_tree = g_list = g_status = g_text_ = nullptr;
    if (g_richEdit) FreeLibrary(g_richEdit);
    g_richEdit = nullptr;
    g_hoverUrl.clear();
    g_width = 0;
    for (HGDIOBJ* o : {reinterpret_cast<HGDIOBJ*>(&g_font), reinterpret_cast<HGDIOBJ*>(&g_background), reinterpret_cast<HGDIOBJ*>(&g_field)}) {
        if (*o) DeleteObject(*o);
        *o = nullptr;
    }
    if (g_classRegistered) UnregisterClassW(kClassName, plugin::Module());
    g_classRegistered = false;
    g_parsed = Parsed();
    g_rows.clear();
    plugin::Host() = nullptr;
}

void Commands(void* context, void (*add)(void*, const TnCommand*)) {
    const TnCommand inspect{"inspect", "Inspect Output (JSON, YAML, CSV)", "ctrl+shift+i"};
    add(context, &inspect);
    const TnCommand close{"close", "Close the Output Inspector", nullptr};
    add(context, &close);
}

void RunCommand(const char* id) {
    if (!id) return;  // null: nothing to do
    const std::string c = id;
    if (c == "inspect") Inspect();
    else if (c == "close") Close();
}

void SettingsChanged() {
    if (!g_panel) return;
    ApplyTheme();
    if (g_mode == View::Text && g_parsed.format != Format::None && IsWindowVisible(g_text_)) FillText();
}

void GetSettingsTab(void* context, void (*provide)(void*, const TnSettingsTab*)) {
    if (!provide) return;
    const std::vector<std::pair<std::string, std::string>> items = {
        {"Panel state", g_width > 0 ? "Open" : "Closed"},
        {"Supported formats", "JSON, YAML, CSV, TSV, Markdown, aligned column tables"},
        {"Views", "Tree, table, and text (Markdown laid out, code coloured)"},
        {"Shortcut", "Ctrl+Shift+I (Inspect Output)"},
    };
    const std::vector<std::pair<std::string, std::string>> actions = {
        {"inspect", "Inspect Active Output"},
    };
    plugin::ProvideSettingsTab(
        context, provide, "Output Inspector",
        "Inspects structured terminal output (selection, last command block, or screen) as a filterable tree or sortable table.",
        "Copy values, jq paths, or rows directly from the inspector side panel.", items, actions);
}

int RunSettingsAction(const char* actionId, void*) {
    if (!actionId) return 0;
    if (std::string(actionId) == "inspect") {
        Inspect();
        return 1;
    }
    return 0;
}

const TnPlugin kPlugin = {
    TN_PLUGIN_API_VERSION,
    "inspector",
    "Output Inspector",
    "JSON, YAML, CSV, column tables and Markdown from a session (the selection, the last command's output or the "
    "screen), in a panel beside the terminal: a tree, a sortable table, or text (Markdown laid out as a document, code "
    "with its syntax coloured), with a filter, and copying of values, jq paths and rows.",
    "1.0",
    Load,
    nullptr,
    Unload,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    Commands,
    RunCommand,
    nullptr,
    nullptr,
    SettingsChanged,
    nullptr,
    nullptr,  // HandleAction
    nullptr,  // SearchFiles
    nullptr,  // ListSecrets
    nullptr,  // ReadSecret
    GetSettingsTab,
    RunSettingsAction,
};

}  // namespace

extern "C" TN_PLUGIN_EXPORT const TnPlugin* TnGetPlugin(void) { return &kPlugin; }
