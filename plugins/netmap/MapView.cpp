// The map's window: a row of buttons, the map itself (drawn with Direct2D, on a canvas window of its own that has the
// keyboard), and a line that says what is happening.
//
// The canvas's window text says what is selected, for screen readers (and the live tests).
#include <windows.h>
#include <windowsx.h>

#include <d2d1.h>
#include <d2d1helper.h>
#include <dwrite.h>
#include <uxtheme.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <set>

#include "../PluginKit.h"
#include "GuardedProc.h"
#include "Netmap.h"

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "uxtheme.lib")

namespace tn::netmap {

namespace {

using Microsoft::WRL::ComPtr;

constexpr wchar_t kClass[] = L"TermiNousNetworkMap";
constexpr wchar_t kCanvasClass[] = L"TermiNousNetworkMapCanvas";
constexpr UINT_PTR kPortsTimer = 1;
constexpr double kLeastZoom = 0.15, kMostZoom = 3.0;
constexpr float kTile = 23;                                      // half of a device's square
constexpr double kReachX = 40, kReachUp = 47, kReachDown = 64;  // what of a device can be clicked, with its name and ports
constexpr double kStep = 10;                                     // moved by Ctrl and an arrow key

enum : int { kIdRefresh = 200, kIdAdd, kIdArrange, kIdFit, kIdControllers, kIdSnmp, kIdStatus };

const wchar_t* Glyph(Kind kind) {  // of Segoe MDL2 Assets
    switch (kind) {
        case Kind::Router: return L"\xE774";
        case Kind::Switch: return L"\xE8AB";
        case Kind::AccessPoint: return L"\xE701";
        case Kind::Server: return L"\xE977";
        case Kind::Storage: return L"\xEDA2";
        case Kind::Computer: return L"\xE7F8";
        case Kind::Phone: return L"\xE8EA";
        case Kind::Printer: return L"\xE749";
        case Kind::Camera: return L"\xE722";
        case Kind::Tv: return L"\xE7F4";
        case Kind::Other: return L"\xE950";
        default: return L"\xE9CE";
    }
}

struct Colours {
    uint32_t background, bar, text, dim, tile, select, border;
    bool dark, contrast;
};

// The stripes of a connection: the outer two by its type, the two inside those by its VLAN, the middle one by its speed.
// Grey is not known. Those of a kind are told apart with the usual kinds of colour blindness too; a faster one stands out
// more from the background.
constexpr size_t kVlanColours = 5;  // for the VLANs with the lowest numbers; the others share one
struct Stripes {
    uint32_t medium[4];  // by Medium
    uint32_t speed[kSpeedClasses];
    uint32_t vlan[kVlanColours], otherVlan, trunk;
};
constexpr Stripes kOnDark = {{0x6B7588, 0xD9772B, 0x12A98A, 0x338CED}, {0x6B7588, 0x8A4DFF, 0xF04FD8, 0xFFB0E0, 0xFFE23B, 0xFFFFFF},
                             {0x55DDDD, 0xDD9955, 0xDD77FF, 0x33FF00, 0x9900FF}, 0xDD0000, 0xFFFFFF};
constexpr Stripes kOnLight = {{0x8791A0, 0xC2620E, 0x00866A, 0x1D5FD6}, {0x8791A0, 0xE0C000, 0xF27AD0, 0xB81FA8, 0x5A1FB5, 0x0A0818},
                              {0x003377, 0x55BB00, 0xFF55FF, 0x770000, 0x7700FF}, 0x007700, 0x0A0818};
constexpr float kLegendWidth = 394, kLegendRow = 17, kLegendGap = 10;

// The VLANs of connections, in order, and what each is drawn in.
struct Vlans {
    std::vector<int> numbers;
    bool trunk = false;
    explicit Vlans(const std::vector<Link>& links) {
        std::set<int> all;
        for (const Link& l : links) {
            if (l.vlan > 0) all.insert(l.vlan);
            trunk = trunk || l.vlan == kTrunk;
        }
        numbers.assign(all.begin(), all.end());
    }
    uint32_t Colour(int vlan, const Stripes& stripes) const {
        if (!vlan) return stripes.speed[0];
        if (vlan == kTrunk) return stripes.trunk;
        const auto at = static_cast<size_t>(std::find(numbers.begin(), numbers.end(), vlan) - numbers.begin());
        return at < kVlanColours ? stripes.vlan[at] : stripes.otherVlan;
    }
    // Those of the legend, from the top.
    std::vector<std::pair<uint32_t, std::string>> Rows(const Stripes& stripes) const {
        std::vector<std::pair<uint32_t, std::string>> rows;
        for (size_t i = 0; i < std::min(numbers.size(), kVlanColours); ++i) rows.emplace_back(stripes.vlan[i], VlanText(numbers[i]));
        if (numbers.size() > kVlanColours) rows.emplace_back(stripes.otherVlan, "Other VLANs");
        if (trunk) rows.emplace_back(stripes.trunk, "Several (trunk)");
        rows.emplace_back(stripes.speed[0], "Not known");
        return rows;
    }
};
// How one connection is drawn.
struct Look {
    uint32_t type, vlan, speed;
    bool dashed, chosen;
};

uint32_t System(int index) {
    const COLORREF c = GetSysColor(index);
    return static_cast<uint32_t>(GetRValue(c)) << 16 | static_cast<uint32_t>(GetGValue(c)) << 8 | GetBValue(c);
}

Colours TheColours() {
    const std::string theme = plugin::Host() ? plugin::Host()->Theme(plugin::Host()->host) : "dark";
    if (theme == "highContrast")
        return {System(COLOR_WINDOW), System(COLOR_WINDOW), System(COLOR_WINDOWTEXT), System(COLOR_WINDOWTEXT),
                System(COLOR_WINDOW), System(COLOR_HIGHLIGHT), System(COLOR_WINDOWTEXT), false, true};
    if (theme == "light")
        return {0xFFFFFF, 0xF3F4F6, 0x1F2937, 0x5B6472, 0xF3F4F6, 0x2563EB, 0xB6BCC6, false, false};
    return {0x11141A, 0x181B22, 0xD6DAE1, 0x9AA3B2, 0x20252F, 0x60A5FA, 0x3A4252, true, false};
}

// Each kind's own colour, for its picture.
uint32_t KindColour(Kind kind, const Colours& c) {
    if (c.contrast) return c.text;
    switch (kind) {
        case Kind::Router: return c.dark ? 0xF59E0B : 0xB45309;
        case Kind::Switch: return c.dark ? 0x34D399 : 0x047857;
        case Kind::AccessPoint: return c.dark ? 0x38BDF8 : 0x0369A1;
        case Kind::Server:
        case Kind::Storage: return c.dark ? 0xA78BFA : 0x6D28D9;
        case Kind::Unknown: return c.dim;
        default: return c.text;
    }
}

// With high contrast too, where they are what says it: those for the background it has.
const Stripes& StripesOn(uint32_t background) {
    return ((background >> 16) & 0xFF) * 3 + ((background >> 8) & 0xFF) * 6 + (background & 0xFF) > 1280 ? kOnLight : kOnDark;
}

D2D1_COLOR_F Colour(uint32_t rgb) {
    return D2D1::ColorF(static_cast<float>((rgb >> 16) & 0xFF) / 255.0f, static_cast<float>((rgb >> 8) & 0xFF) / 255.0f,
                        static_cast<float>(rgb & 0xFF) / 255.0f);
}
COLORREF Gdi(uint32_t rgb) { return RGB((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF); }

// A menu whose items are what they do.
class Menu {
public:
    ~Menu() { DestroyMenu(menu_); }
    Menu() = default;
    Menu(const Menu&) = delete;
    Menu& operator=(const Menu&) = delete;

    HMENU Sub(const std::string& label, HMENU in = nullptr) {
        HMENU sub = CreatePopupMenu();
        AppendMenuW(in ? in : menu_, MF_POPUP, reinterpret_cast<UINT_PTR>(sub), Text(label).c_str());
        return sub;
    }
    void Add(const std::string& label, std::function<void()> action, UINT flags = 0, HMENU in = nullptr) {
        actions_.push_back(std::move(action));
        AppendMenuW(in ? in : menu_, MF_STRING | flags, actions_.size(), Text(label).c_str());
    }
    void Line() { AppendMenuW(menu_, MF_SEPARATOR, 0, nullptr); }
    // Shows it, and gives what was chosen.
    std::function<void()> Show(HWND owner, POINT at) {
        const int id = TrackPopupMenu(menu_, TPM_RETURNCMD | TPM_RIGHTBUTTON, at.x, at.y, 0, owner, nullptr);
        return id > 0 && static_cast<size_t>(id) <= actions_.size() ? actions_[static_cast<size_t>(id) - 1] : nullptr;
    }

private:
    static std::wstring Text(const std::string& label) {  // an '&' in a name isn't a mark for a key
        std::wstring out;
        for (const wchar_t c : Utf8ToWide(label)) out.append(c == L'&' ? 2 : 1, c);
        return out;
    }
    HMENU menu_ = CreatePopupMenu();
    std::vector<std::function<void()>> actions_;
};

}  // namespace

struct MapView::State {
    HWND window = nullptr, canvas = nullptr, status = nullptr;
    std::vector<HWND> buttons;
    HFONT font = nullptr;
    HBRUSH bar = nullptr;
    Colours colours = TheColours();

    ComPtr<ID2D1Factory> d2d;
    ComPtr<IDWriteFactory> dwrite;
    ComPtr<ID2D1HwndRenderTarget> target;
    ComPtr<ID2D1SolidColorBrush> brush;
    ComPtr<ID2D1StrokeStyle> dashes;
    ComPtr<IDWriteTextFormat> nameFormat, smallFormat, legendFormat, glyphFormat;

    double zoom = 1, middleX = 0, middleY = 0;  // the point of the map in the middle of the canvas
    bool fits = true;                           // shown whole, until the user moves it
    int selected = 0;
    int connecting = 0;  // the device to connect: the next one chosen is what to

    enum class Drag { None, Pressed, Device, Canvas } drag = Drag::None;
    POINT pressed{};
    double grabX = 0, grabY = 0;  // where on the device, or of the map, it was taken hold of
    double wasX = 0, wasY = 0;
    bool wasPlaced = false;
    int dropOn = 0;

    int menuFor = 0;  // the device whose ports are looked for, to show its menu
    POINT menuAt{};

    // --- Making it

    float Scale() const { return static_cast<float>(GetDpiForWindow(window)) / 96.0f; }
    int Px(int dip) const { return MulDiv(dip, static_cast<int>(GetDpiForWindow(window)), 96); }

    void Build() {
        const struct {
            int id;
            const wchar_t* text;
        } wanted[] = {{kIdRefresh, L"&Refresh"},          {kIdAdd, L"&Add Device..."}, {kIdArrange, L"Arra&nge"}, {kIdFit, L"&Fit"},
                      {kIdControllers, L"&Controllers..."}, {kIdSnmp, L"&SNMP..."},      {IDHELP, L"&Help"}};
        for (const auto& b : wanted)
            buttons.push_back(CreateWindowExW(0, L"BUTTON", b.text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 10, 10, window,
                                              reinterpret_cast<HMENU>(static_cast<INT_PTR>(b.id)), plugin::Module(), nullptr));
        canvas = CreateWindowExW(0, kCanvasClass, L"Network map", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 0, 10, 10, window, nullptr, plugin::Module(), this);
        status = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, 0, 0, 10, 10, window,
                                 reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdStatus)), plugin::Module(), nullptr);
        MakeFont();
        ApplyTheme();
        Update();
        Layout();
    }
    void MakeFont() {
        if (font) DeleteObject(font);
        NONCLIENTMETRICSW m{sizeof(m)};
        SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(m), &m, 0, GetDpiForWindow(window));
        font = CreateFontIndirectW(&m.lfMessageFont);
        for (HWND h : buttons) SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        SendMessageW(status, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    }
    void ApplyTheme() {
        colours = TheColours();
        if (bar) DeleteObject(bar);
        bar = CreateSolidBrush(Gdi(colours.bar));
        for (HWND h : buttons) SetWindowTheme(h, colours.dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
        InvalidateRect(window, nullptr, TRUE);
    }
    void Layout() {
        RECT rc{};
        GetClientRect(window, &rc);
        const int gap = Px(4), height = Px(24);
        int x = gap, y = gap;
        HDC dc = GetDC(window);
        const HGDIOBJ old = SelectObject(dc, font);
        for (HWND h : buttons) {
            wchar_t text[64] = {};
            const int length = GetWindowTextW(h, text, 64);
            SIZE size{};
            GetTextExtentPoint32W(dc, text, length, &size);
            const int width = size.cx + Px(16);
            if (x > gap && x + width > rc.right - gap) {  // another row, in a narrow pane
                x = gap;
                y += height + gap;
            }
            MoveWindow(h, x, y, width, height, TRUE);
            x += width + gap;
        }
        SelectObject(dc, old);
        ReleaseDC(window, dc);
        const int top = y + height + gap, foot = Px(22);
        MoveWindow(canvas, 0, top, rc.right, std::max<int>(0, rc.bottom - top - foot), TRUE);
        MoveWindow(status, Px(8), std::max<int>(top, rc.bottom - foot + Px(3)), std::max<int>(0, rc.right - Px(16)), foot - Px(4), TRUE);
    }
    void Free() {
        if (font) DeleteObject(font);
        if (bar) DeleteObject(bar);
        font = nullptr;
        bar = nullptr;
    }

    // --- Where things are

    D2D1_SIZE_F Size() const {
        RECT rc{};
        GetClientRect(canvas, &rc);
        return {static_cast<float>(rc.right) / Scale(), static_cast<float>(rc.bottom) / Scale()};
    }
    void ToMap(POINT at, double& x, double& y) const {
        const D2D1_SIZE_F size = Size();
        x = (at.x / Scale() - size.width / 2) / zoom + middleX;
        y = (at.y / Scale() - size.height / 2) / zoom + middleY;
    }
    POINT ToScreen(double x, double y) const {
        const D2D1_SIZE_F size = Size();
        POINT at{static_cast<LONG>(((x - middleX) * zoom + size.width / 2) * Scale()),
                 static_cast<LONG>(((y - middleY) * zoom + size.height / 2) * Scale())};
        ClientToScreen(canvas, &at);
        return at;
    }
    int DeviceAt(POINT at, int but = 0) const {
        double x = 0, y = 0;
        ToMap(at, x, y);
        const auto& devices = TheApp().map.devices;
        const std::map<int, Box> boxes = Boxes(TheApp().map, TheApp().map.Shown());
        for (size_t i = devices.size(); i-- > 0;) {
            const Device& d = devices[i];
            if (d.hidden || d.id == but) continue;
            const Box& b = boxes.at(d.id);
            if (std::abs(x - d.x) <= (b.ports ? b.halfWidth : kReachX) && y >= d.y - b.up - 4 && y <= d.y + (b.ports ? b.down : kReachDown)) return d.id;
        }
        return 0;
    }
    void Fit() {
        double left = 0, right = 0, top = 0, bottom = 0;
        bool any = false;
        const std::map<int, Box> boxes = Boxes(TheApp().map, TheApp().map.Shown());
        for (const Device& d : TheApp().map.devices) {
            if (d.hidden) continue;
            const double wider = std::max(0.0, boxes.at(d.id).halfWidth + 10 - kCellWidth / 2);
            left = any ? std::min(left, d.x - wider) : d.x - wider;
            right = any ? std::max(right, d.x + wider) : d.x + wider;
            top = any ? std::min(top, d.y) : d.y;
            bottom = any ? std::max(bottom, d.y) : d.y;
            any = true;
        }
        const D2D1_SIZE_F size = Size();
        const auto fitIn = [&](const D2D1_RECT_F& in) {
            zoom = std::clamp(std::min({1.0, (in.right - in.left) / (right - left + kCellWidth), (in.bottom - in.top) / (bottom - top + kCellHeight)}),
                              kLeastZoom, 1.0);
            middleX = (left + right) / 2 - ((in.left + in.right) / 2 - size.width / 2) / zoom;
            middleY = (top + bottom) / 2 - ((in.top + in.bottom) / 2 - size.height / 2) / zoom;
        };
        fitIn({0, 0, size.width, size.height});
        const D2D1_RECT_F legend = LegendAt();
        const bool covered = std::any_of(TheApp().map.devices.begin(), TheApp().map.devices.end(), [&](const Device& d) {
            const double x = (d.x - middleX) * zoom + size.width / 2, y = (d.y - middleY) * zoom + size.height / 2;
            if (d.hidden) return false;
            const double wide = std::max(kReachX, boxes.at(d.id).halfWidth) * zoom;
            return x + wide > legend.left && x - wide < legend.right && y + kReachDown * zoom > legend.top &&
                   y - kReachUp * zoom < legend.bottom;
        });
        if (!covered) return;
        // Beside the legend, or above or below it: where the map is larger. In a small window, under it after all.
        const bool atRight = (TheApp().legend & 1) != 0, atBottom = (TheApp().legend & 2) != 0;
        const D2D1_RECT_F beside = {atRight ? 0 : legend.right, 0, atRight ? legend.left : size.width, size.height},
                          along = {0, atBottom ? 0 : legend.bottom, size.width, atBottom ? legend.top : size.height};
        if (beside.right - beside.left < kCellWidth && along.bottom - along.top < kCellHeight) return;
        fitIn(beside);
        const double wide = zoom;
        fitIn(along);
        if (wide >= zoom && beside.right - beside.left >= kCellWidth) fitIn(beside);
    }
    D2D1_RECT_F LegendAt() const {
        const D2D1_SIZE_F size = Size();
        const size_t rows = std::max<size_t>(kSpeedClasses, Vlans(TheApp().map.Shown()).Rows(kOnDark).size());
        const float height = 28 + kLegendRow * static_cast<float>(rows);
        const float x = TheApp().legend & 1 ? size.width - kLegendWidth - kLegendGap : kLegendGap,
                    y = TheApp().legend & 2 ? size.height - height - kLegendGap : kLegendGap;
        return {x, y, x + kLegendWidth, y + height};
    }
    bool OnLegend(POINT at) const {
        const D2D1_RECT_F r = LegendAt();
        const float x = static_cast<float>(at.x) / Scale(), y = static_cast<float>(at.y) / Scale();
        return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
    }
    // The connection under the mouse, if no device is.
    bool LinkAt(POINT at, Link& found) const {
        double x = 0, y = 0;
        ToMap(at, x, y);
        double least = 7 / zoom;
        bool any = false;
        for (const Route& r : Routes(TheApp().map))
            for (size_t i = 1; i < r.points.size(); ++i) {  // each of them across or down
                const Spot &a = r.points[i - 1], &b = r.points[i];
                const double away = std::hypot(x - std::clamp(x, std::min(a.x, b.x), std::max(a.x, b.x)), y - std::clamp(y, std::min(a.y, b.y), std::max(a.y, b.y)));
                if (away >= least) continue;
                least = away;
                found = r.link;
                any = true;
            }
        return any;
    }
    void Zoom(double by, POINT at) {
        double x = 0, y = 0;
        ToMap(at, x, y);
        const double now = std::clamp(zoom * by, kLeastZoom, kMostZoom);
        // What is under the mouse stays there.
        middleX = x - (x - middleX) * zoom / now;
        middleY = y - (y - middleY) * zoom / now;
        zoom = now;
        fits = false;
        Draw();
    }
    POINT Centre() const {
        RECT rc{};
        GetClientRect(canvas, &rc);
        return {rc.right / 2, rc.bottom / 2};
    }
    void Draw() const { InvalidateRect(canvas, nullptr, FALSE); }

    // --- What it says

    static std::string HowConnected(const Link& l) {  // "Fibre, 10 Gbps, VLAN 20"
        std::string how = l.medium == Medium::Unknown ? "" : MediumLabel(l.medium);
        for (const std::string& more : {SpeedText(l.speed), VlanText(l.vlan)})
            if (!more.empty()) how += (how.empty() ? "" : ", ") + more;
        return how;
    }
    static std::string PortsText(const std::vector<DevicePort>& ports, const std::map<int, std::string>& names = {}) {  // "port 22", "ports 22, 3000 Grafana"
        std::string text;
        for (const DevicePort& p : ports) {
            const auto name = names.find(p.port.port);
            text += (text.empty() ? ports.size() == 1 ? "port " : "ports " : ", ") + std::to_string(p.port.port) + (name == names.end() ? "" : " " + name->second);
        }
        return text;
    }
    std::string Describe(const Device& d) const {
        std::string text = d.Name() + ", " + KindLabel(d.kind);
        if (!d.host.empty() && d.host != d.Name()) text += ", " + d.host;
        for (const std::string& a : d.aliases) text += ", " + a;
        if (const std::string ports = PortsText(PortsOf(d), d.portNames); !ports.empty()) text += ", " + ports;
        std::string joined;
        const Map& map = TheApp().map;
        for (const Link& l : map.Shown()) {
            if (l.from != d.id && l.to != d.id) continue;
            const Device* other = map.Find(l.from == d.id ? l.to : l.from);
            joined += (joined.empty() ? "" : ", ") + other->Name();
            std::string how = HowConnected(l);
            if (const std::string& port = l.PortOf(other->id); !port.empty()) how = port + " there" + (how.empty() ? "" : ", ") + how;
            if (const std::string& port = l.PortOf(d.id); !port.empty()) how = port + " here" + (how.empty() ? "" : ", ") + how;
            if (!how.empty()) joined += " (" + how + ")";
        }
        text += joined.empty() ? "; not connected" : "; connected to " + joined;
        if (!d.details.empty()) text += "; " + d.details;
        return text;
    }
    void Update() {
        const App& app = TheApp();
        const Device* d = app.map.Find(selected);
        if (!d || d->hidden) selected = 0;
        if (const Device* c = app.map.Find(connecting); !c || c->hidden) connecting = 0;
        if (const Device* o = app.map.Find(dropOn); !o || o->hidden) dropOn = 0;
        size_t shown = 0, hidden = 0;
        for (const Device& o : app.map.devices) ++(o.hidden ? hidden : shown);
        const std::string count = std::to_string(shown) + (shown == 1 ? " device" : " devices") + (hidden ? ", " + std::to_string(hidden) + " hidden" : "");
        const std::string says = selected ? Describe(*d) : "Network map, " + count;
        SetIfNew(canvas, says);
        std::string line = connecting ? "Choose what " + app.map.Find(connecting)->Name() + " is connected to: click it, or go to it with the arrow keys and press Enter. Esc cancels."
                           : menuFor   ? "Looking for open ports..."
                           : drag == Drag::Device && dropOn ? "Let go to connect it to " + app.map.Find(dropOn)->Name() + "."
                           : !app.status.empty()            ? app.status
                           : selected                       ? says
                                                            : count + "." + (app.refreshed > 0 ? " Last refreshed " + WhenText(app.refreshed) + "." : "") + " Drag devices to arrange them; drop one on another to connect them. Right-click for more.";
        SetIfNew(status, line);
        SetIfNew(buttons.front(), app.refreshing ? "&Stop" : "&Refresh");
    }
    static void SetIfNew(HWND h, const std::string& text) {
        const std::wstring wide = Utf8ToWide(text);
        std::wstring now(static_cast<size_t>(GetWindowTextLengthW(h)) + 1, L'\0');
        now.resize(static_cast<size_t>(GetWindowTextW(h, now.data(), static_cast<int>(now.size()))));
        if (now == wide) return;
        SetWindowTextW(h, wide.c_str());
        NotifyWinEvent(EVENT_OBJECT_NAMECHANGE, h, OBJID_CLIENT, CHILDID_SELF);
    }
    void Select(int id) {
        if (selected != id) TheApp().status.clear();
        selected = id;
        MapView::RedrawAll();
    }

    // --- Drawing

    bool MakeTarget() {
        if (target && brush) return true;
        if (!d2d && FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d.GetAddressOf()))) return false;
        if (!dwrite && FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                                  reinterpret_cast<IUnknown**>(dwrite.GetAddressOf()))))
            return false;
        if (!legendFormat) {  // the last made
            const auto format = [&](const wchar_t* face, float size, ComPtr<IDWriteTextFormat>& out) {
                if (FAILED(dwrite->CreateTextFormat(face, nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                                    size, L"en-us", out.ReleaseAndGetAddressOf())))
                    return false;
                out->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                out->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                out->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
                ComPtr<IDWriteInlineObject> ellipsis;
                if (SUCCEEDED(dwrite->CreateEllipsisTrimmingSign(out.Get(), ellipsis.GetAddressOf()))) out->SetTrimming(&trimming, ellipsis.Get());
                return true;
            };
            if (!format(L"Segoe UI", 12, nameFormat) || !format(L"Segoe UI", 10, smallFormat) || !format(L"Segoe MDL2 Assets", 24, glyphFormat)) return false;
            if (!format(L"Segoe UI", 11, legendFormat)) return false;
            legendFormat->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
            const float pattern[] = {0.9f, 0.45f};  // times the width of the line
            d2d->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_LINE_JOIN_MITER, 10,
                                                               D2D1_DASH_STYLE_CUSTOM),
                                   pattern, 2, dashes.GetAddressOf());
        }
        RECT rc{};
        GetClientRect(canvas, &rc);
        const float dpi = Scale() * 96;
        if (FAILED(d2d->CreateHwndRenderTarget(
                D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(), dpi, dpi),
                D2D1::HwndRenderTargetProperties(canvas, D2D1::SizeU(static_cast<UINT32>(rc.right), static_cast<UINT32>(rc.bottom))),
                target.ReleaseAndGetAddressOf())))
            return false;
        return SUCCEEDED(target->CreateSolidColorBrush(Colour(0), brush.ReleaseAndGetAddressOf()));
    }
    void DropTarget() {
        brush.Reset();
        target.Reset();
    }

    void Text(const std::string& s, IDWriteTextFormat* format, D2D1_RECT_F where, uint32_t colour) const {
        const std::wstring wide = Utf8ToWide(s);
        brush->SetColor(Colour(colour));
        target->DrawText(wide.c_str(), static_cast<UINT32>(wide.size()), format, where, brush.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }

    // In the middle of `where`, with the background behind it, so that a line under it doesn't cross it out.
    void TextOverLines(const std::string& s, IDWriteTextFormat* format, D2D1_RECT_F where, uint32_t colour) const {
        ComPtr<IDWriteTextLayout> layout;
        const std::wstring wide = Utf8ToWide(s);
        DWRITE_TEXT_METRICS m{};
        if (SUCCEEDED(dwrite->CreateTextLayout(wide.c_str(), static_cast<UINT32>(wide.size()), format, where.right - where.left, where.bottom - where.top,
                                               layout.GetAddressOf())) &&
            SUCCEEDED(layout->GetMetrics(&m))) {
            brush->SetColor(Colour(colours.background));
            const float x = (where.left + where.right) / 2, half = std::min(m.width / 2 + 2, (where.right - where.left) / 2);
            target->FillRectangle(D2D1::RectF(x - half, where.top, x + half, where.bottom), brush.Get());
        }
        Text(s, format, where, colour);
    }

    void Paint() {
        PAINTSTRUCT ps{};
        BeginPaint(canvas, &ps);
        if (MakeTarget()) {
            target->BeginDraw();
            DrawMap();
            if (target->EndDraw() == D2DERR_RECREATE_TARGET) {
                DropTarget();
                Draw();
            }
        }
        EndPaint(canvas, &ps);
    }

    void DrawStripes(D2D1_POINT_2F from, D2D1_POINT_2F to, const Look& look, float width) const {
        Stripe(look, width, [&](float wide, ID2D1StrokeStyle* style) { target->DrawLine(from, to, brush.Get(), wide, style); });
    }
    // From the outside in, each over the one before, with a gap between them.
    void Stripe(const Look& look, float width, const std::function<void(float, ID2D1StrokeStyle*)>& draw) const {
        const float gap = width * 0.35f, whole = width * 5 + gap * 4;
        if (look.chosen) {
            brush->SetColor(Colour(colours.select));
            brush->SetOpacity(0.45f);
            draw(whole + width * 3, nullptr);
            brush->SetOpacity(1);
        }
        brush->SetColor(Colour(look.type));
        draw(whole, look.dashed ? dashes.Get() : nullptr);
        brush->SetColor(Colour(colours.background));
        draw(whole - width * 2, nullptr);
        brush->SetColor(Colour(look.vlan));
        draw(width * 3 + gap * 2, nullptr);
        brush->SetColor(Colour(colours.background));
        draw(width + gap * 2, nullptr);
        brush->SetColor(Colour(look.speed));
        draw(width, nullptr);
    }

    void DrawRoute(const Route& r, const Look& look, float width) const {
        ComPtr<ID2D1PathGeometry> path;
        ComPtr<ID2D1GeometrySink> sink;
        if (r.points.size() < 2 || FAILED(d2d->CreatePathGeometry(path.GetAddressOf())) || FAILED(path->Open(sink.GetAddressOf()))) return;
        // From the top, so that the dashes of lines that begin as one fall on each other.
        const bool turned = r.points.front().y > r.points.back().y;
        const auto at = [&](size_t n) {
            const size_t i = turned ? r.points.size() - 1 - n : n;
            return D2D1::Point2F(static_cast<float>(r.points[i].x), static_cast<float>(r.points[i].y));
        };
        sink->BeginFigure(at(0), D2D1_FIGURE_BEGIN_HOLLOW);
        for (size_t i = 1; i < r.points.size(); ++i) sink->AddLine(at(i));
        sink->EndFigure(D2D1_FIGURE_END_OPEN);
        if (FAILED(sink->Close())) return;
        Stripe(look, width, [&](float wide, ID2D1StrokeStyle* style) { target->DrawGeometry(path.Get(), brush.Get(), wide, style); });
    }

    // A switch as it is from the front: its name, and its ports from the left, in two rows the odd ones above. Those in
    // use have the colour of their speed.
    void DrawSwitch(const Device& d, const Box& b, const std::map<int, uint32_t>& used, bool readable) const {
        const float x = static_cast<float>(d.x), top = static_cast<float>(d.y - b.up), half = static_cast<float>(b.halfWidth);
        const float pitch = static_cast<float>(kPortPitch), first = top + static_cast<float>(kPlateHeader);
        const int columns = (b.ports + b.rows - 1) / b.rows;
        for (int port = 1; port <= b.ports; ++port) {
            const float px = x + (static_cast<float>((port - 1) / b.rows) - static_cast<float>(columns) / 2) * pitch + 2;
            const float py = first + static_cast<float>((port - 1) % b.rows) * pitch;
            const D2D1_RECT_F socket = D2D1::RectF(px, py, px + pitch - 4, py + pitch - 5);
            const auto it = used.find(port);
            brush->SetColor(Colour(it == used.end() ? colours.background : it->second));
            target->FillRectangle(socket, brush.Get());
            brush->SetColor(Colour(it == used.end() ? colours.border : colours.dim));
            target->DrawRectangle(socket, brush.Get());
            if (!readable) continue;
            const uint32_t on = it == used.end() ? colours.background : it->second;
            const bool pale = ((on >> 16) & 0xFF) * 3 + ((on >> 8) & 0xFF) * 6 + (on & 0xFF) > 1150;
            Text(std::to_string(port), smallFormat.Get(), {socket.left, socket.top + 3, socket.right, socket.bottom},
                 it == used.end() ? colours.dim : pale ? 0x101010 : 0xFFFFFF);
        }
        brush->SetColor(Colour(KindColour(d.kind, colours)));
        target->FillRectangle(D2D1::RectF(x - half + 1, top + 5, x - half + 4, first - 5), brush.Get());
        if (!readable) return;
        const std::string name = d.Name();
        const bool both = !d.host.empty() && d.host != name;
        Text(name, nameFormat.Get(), D2D1::RectF(x - half + 6, top + (both ? 3 : 8), x + half - 6, top + (both ? 18 : 23)), colours.text);
        if (both) Text(d.host, smallFormat.Get(), D2D1::RectF(x - half + 6, top + 17, x + half - 6, top + 30), colours.dim);
    }

    void DrawLegend() const {
        const Stripes& stripes = StripesOn(colours.background);
        const D2D1_RECT_F at = LegendAt();
        const D2D1_ROUNDED_RECT box = D2D1::RoundedRect(at, 6, 6);
        brush->SetColor(Colour(colours.background));
        target->FillRoundedRectangle(box, brush.Get());
        brush->SetColor(Colour(colours.border));
        target->DrawRoundedRectangle(box, brush.Get());
        const auto column = [&](float x, float width, const char* title, size_t count, const std::function<Look(size_t)>& look,
                                const std::function<std::string(size_t)>& label) {
            Text(title, legendFormat.Get(), {x, at.top + 5, x + width, at.top + 20}, colours.text);
            for (size_t i = 0; i < count; ++i) {
                const float y = at.top + 22 + kLegendRow * static_cast<float>(i), middle = y + kLegendRow / 2;
                DrawStripes(D2D1::Point2F(x, middle), D2D1::Point2F(x + 26, middle), look(i), 2);
                Text(label(i), legendFormat.Get(), {x + 32, y, x + width, y + kLegendRow}, colours.dim);
            }
        };
        const uint32_t grey = stripes.speed[0];
        const auto rows = Vlans(TheApp().map.Shown()).Rows(stripes);
        // "Not known", the first of each, is the last here.
        column(at.left + 10, 106, "Outside: type", 4,
               [&](size_t i) { return Look{stripes.medium[(i + 1) % 4], grey, grey, static_cast<Medium>((i + 1) % 4) == Medium::Wireless, false}; },
               [](size_t i) { return std::string(MediumLabel(static_cast<Medium>((i + 1) % 4))); });
        column(at.left + 124, 124, "Between: VLAN", rows.size(), [&](size_t i) { return Look{grey, rows[i].first, grey, false, false}; },
               [&](size_t i) { return rows[i].second; });
        column(at.left + 256, 132, "Middle: speed", kSpeedClasses,
               [&](size_t i) { return Look{grey, grey, stripes.speed[(i + 1) % kSpeedClasses], false, false}; },
               [](size_t i) { return std::string(SpeedClassLabel(static_cast<int>(i + 1) % kSpeedClasses)); });
    }

    void DrawMap() {
        const Map& map = TheApp().map;
        const D2D1_SIZE_F size = target->GetSize();
        if (fits && drag == Drag::None) Fit();
        target->SetTransform(D2D1::Matrix3x2F::Identity());
        target->Clear(Colour(colours.background));
        target->SetTransform(D2D1::Matrix3x2F(static_cast<float>(zoom), 0, 0, static_cast<float>(zoom), static_cast<float>(size.width / 2 - middleX * zoom),
                                              static_cast<float>(size.height / 2 - middleY * zoom)));
        const double halfWidth = size.width / 2 / zoom, halfHeight = size.height / 2 / zoom;
        const bool readable = zoom >= 0.45;
        const std::vector<Link> shown = map.Shown();
        const std::map<int, Box> boxes = Boxes(map, shown);
        std::vector<Route> routes = RouteLinks(boxes, shown);
        // The chosen device's last, so that they are on top.
        const auto of = [&](const Route& r) { return selected && (r.link.from == selected || r.link.to == selected); };
        std::stable_partition(routes.begin(), routes.end(), [&](const Route& r) { return !of(r); });
        std::vector<std::pair<std::string, D2D1_RECT_F>> ports;
        std::map<int, std::map<int, uint32_t>> used;  // the ports of each switch, with the colour of their speed
        const Stripes& stripes = StripesOn(colours.background);
        const Vlans vlans(shown);
        const float width = std::clamp(static_cast<float>(1 / zoom), 2.0f, 2.4f);  // a pixel each on a smaller map, but never up to the next line
        for (const Route& r : routes) {
            const Link& l = r.link;
            const uint32_t speed = stripes.speed[SpeedClass(l.speed)];
            for (const int id : {l.from, l.to})
                if (const int port = PortNumber(l.PortOf(id))) used[id][port] = speed;
            const auto [x1, x2] = std::minmax_element(r.points.begin(), r.points.end(), [](const Spot& a, const Spot& b) { return a.x < b.x; });
            const auto [y1, y2] = std::minmax_element(r.points.begin(), r.points.end(), [](const Spot& a, const Spot& b) { return a.y < b.y; });
            if (x2->x < middleX - halfWidth || x1->x > middleX + halfWidth || y2->y < middleY - halfHeight || y1->y > middleY + halfHeight) continue;
            DrawRoute(r, {stripes.medium[static_cast<size_t>(l.medium)], vlans.Colour(l.vlan, stripes), speed, l.medium == Medium::Wireless, of(r)}, width);
            if (!readable) continue;
            // Each port next to its device. A switch's is its number, as there are many side by side.
            const auto label = [&](int id, const Spot& at) {
                const std::string& port = l.PortOf(id);
                if (port.empty() || (r.shared && !boxes.at(id).ports && boxes.at(id).y < boxes.at(id == l.from ? l.to : l.from).y)) return;
                const int number = boxes.at(id).ports ? PortNumber(port) : 0;
                const float x = static_cast<float>(at.x), y = static_cast<float>(at.y), wide = number ? 8.0f : 45.0f;
                ports.emplace_back(number ? std::to_string(number) : ShortPort(port), D2D1::RectF(x - wide, y - 7, x + wide, y + 7));
            };
            label(l.from, r.portAt);
            label(l.to, r.farPortAt);
        }
        for (const auto& [port, where] : ports) TextOverLines(port, smallFormat.Get(), where, colours.text);
        const bool focused = GetFocus() == canvas;
        for (const Device& d : map.devices) {
            if (d.hidden || std::abs(d.x - middleX) > halfWidth + std::max(80.0, boxes.at(d.id).halfWidth) || std::abs(d.y - middleY) > halfHeight + 60) continue;
            const Box& box = boxes.at(d.id);
            const float x = static_cast<float>(d.x), y = static_cast<float>(d.y);
            const bool chosen = d.id == selected, marked = d.id == dropOn || d.id == connecting;
            const D2D1_ROUNDED_RECT tile = D2D1::RoundedRect(D2D1::RectF(x - static_cast<float>(box.halfWidth), y - static_cast<float>(box.up),
                                                                           x + static_cast<float>(box.halfWidth), y + static_cast<float>(box.down)),
                                                              box.ports ? 5.0f : 9.0f, box.ports ? 5.0f : 9.0f);
            brush->SetColor(Colour(colours.tile));
            target->FillRoundedRectangle(tile, brush.Get());
            brush->SetColor(Colour(chosen || marked ? colours.select : colours.border));
            target->DrawRoundedRectangle(tile, brush.Get(), marked ? 4.0f : chosen ? (focused ? 3.0f : 2.0f) : 1.0f);
            if (box.ports) {
                DrawSwitch(d, box, used[d.id], readable || chosen);
                continue;
            }
            brush->SetColor(Colour(KindColour(d.kind, colours)));
            const wchar_t* glyph = Glyph(d.kind);
            target->DrawText(glyph, 1, glyphFormat.Get(), D2D1::RectF(x - kTile, y - kTile, x + kTile, y + kTile), brush.Get());
            if (!readable && !chosen) continue;
            const float half = static_cast<float>(kCellWidth) / 2 - 4;
            const std::string name = d.Name();
            TextOverLines(name, nameFormat.Get(), D2D1::RectF(x - half, y + kTile + 2, x + half, y + kTile + 17), colours.text);
            if (!d.host.empty() && d.host != name)
                TextOverLines(d.host, smallFormat.Get(), D2D1::RectF(x - half, y + kTile + 16, x + half, y + kTile + 29), colours.dim);
            const std::vector<DevicePort> open = PortsOf(d);
            if (open.empty()) continue;
            const float under = y + kTile + (!d.host.empty() && d.host != name ? 28.0f : 16.0f);
            TextOverLines(open.size() > 4 ? std::to_string(open.size()) + " ports" : PortsText(open), smallFormat.Get(), D2D1::RectF(x - half, under, x + half, under + 13), colours.dim);
        }
        target->SetTransform(D2D1::Matrix3x2F::Identity());
        DrawLegend();
    }

    // --- Changing it

    void Move(int id, double x, double y) const {
        Device* d = TheApp().map.Find(id);
        if (!d) return;
        d->x = std::round(x);
        d->y = std::round(y);
        d->positioned = d->placed = true;
    }
    void Join(int a, int b) const {
        Map& map = TheApp().map;
        const Device *da = map.Find(a), *db = map.Find(b);
        if (!da || !db || a == b) return;
        TheApp().status = da->Name() + " is now connected to " + db->Name() + ".";
        Connect(map, a, b);
        Changed();
    }
    void RemoveDevice(int id) {
        Map& map = TheApp().map;
        const Device* d = map.Find(id);
        if (!d) return;
        const std::string name = d->Name();
        Remove(map, id);
        const bool hidden = map.Find(id) != nullptr;
        TheApp().status = hidden ? name + " is hidden. Right-click an empty part of the map to show hidden devices again." : name + " is taken off the map.";
        Changed();
    }
    void EditDevice(int id) {
        const Device* d = TheApp().map.Find(id);
        if (!d) return;
        Device edited = *d;
        const HWND me = canvas;  // the tab can be closed while the dialog is open, and this with it
        if (!ShowDeviceDialog(plugin::MainWindow(), edited, false)) return;
        Map& map = TheApp().map;
        Device* now = map.Find(id);
        if (!now) return;
        *now = edited;
        // Another with the same MAC address is the same device.
        if (!edited.mac.empty())
            for (size_t i = 0; i < map.devices.size(); ++i)
                if (const Device& o = map.devices[i]; o.id != id && o.mac == edited.mac && o.lookup.empty()) {
                    Absorb(map, id, o.id);
                    break;
                }
        const Device* united = UniteAt(id, edited.host);
        if (united && IsWindow(me) && selected == id) selected = united->id;
        SaveDetails(united ? united->id : id);
    }
    // A device may have been given the address of another, and is that one then. The one that is there now.
    const Device* UniteAt(int id, const std::string& host) {
        Map& map = TheApp().map;
        Unite(map);
        const auto it = std::find_if(map.devices.begin(), map.devices.end(), [&](const Device& d) { return d.id == id || (!map.Find(id) && !host.empty() && _stricmp(d.host.c_str(), host.c_str()) == 0); });
        if (it == map.devices.end()) return nullptr;
        return &*it;
    }
    void NamePorts(int id) const {
        const Device* d = TheApp().map.Find(id);
        if (!d) return;
        std::map<int, std::string> found, names = d->portNames;
        for (const auto& [port, name] : names) found[port] = "Not found the last time";
        for (const DevicePort& p : PortsOf(*d)) {
            const std::string text = scan::PortText(p.port, Services());
            const size_t space = text.find(' ');
            found[p.port.port] = space != std::string::npos ? text.substr(space + 1) : p.saved.empty() ? "" : p.saved.front().choice.label;
        }
        const std::string name = d->Name();
        if (!ShowPortNamesDialog(plugin::MainWindow(), name, found, names)) return;
        Device* now = TheApp().map.Find(id);
        if (!now || now->portNames == names) return;
        now->portNames = std::move(names);
        TheApp().status = "The names of the ports of " + name + " are saved.";
        SaveDetails(id);
    }
    void EditConnection(int a, int b) const {
        const Map& map = TheApp().map;
        const Device *da = map.Find(a), *db = map.Find(b);
        if (!da || !db) return;
        const std::string from = da->Name(), to = db->Name();
        const Link was = map.Between(a, b, true);
        Link mine = was;
        if (!ShowConnectionDialog(plugin::MainWindow(), from, to, map.Between(a, b, false), mine) || mine == was) return;
        SetConnection(TheApp().map, mine);
        TheApp().status = "The connection of " + from + " and " + to + " is changed.";
        Changed();
    }
    void AddDevice(const POINT* at) {
        Device d;
        double x = 0, y = 0;
        if (at) ToMap(*at, x, y);
        const HWND me = canvas;  // the tab can be closed while the dialog is open, and this with it
        if (!ShowDeviceDialog(plugin::MainWindow(), d, true)) return;
        Map& map = TheApp().map;
        if (map.devices.size() >= kMostDevices) return SetStatus("The map is full: it can have " + std::to_string(kMostDevices) + " devices.");
        d.id = map.NewId();
        d.byHand = true;
        d.nameByHand = !d.name.empty();
        if (at) {
            d.x = std::round(x);
            d.y = std::round(y);
            d.positioned = d.placed = true;
        }
        map.devices.push_back(d);
        const size_t count = map.devices.size();
        const Device* now = UniteAt(d.id, d.host);
        const int id = now ? now->id : d.id;
        TheApp().status = map.devices.size() == count ? d.Name() + " is added. Drop it on another device to connect them."
                                                      : "The device at " + d.host + " was on the map already: it has what you typed now.";
        Place(map, Arrange::Missing);
        if (IsWindow(me)) selected = id;
        SaveDetails(id);
    }
    void ArrangeAll() const {
        Map& map = TheApp().map;
        const auto placed = std::count_if(map.devices.begin(), map.devices.end(), [](const Device& d) { return d.placed; });
        if (const InBox open; placed && MessageBoxW(plugin::MainWindow(),
                                  Utf8ToWide("Arrange the whole map? " + std::string(placed == 1 ? "The device" : "The " + std::to_string(placed) + " devices") +
                                             " you placed yourself will be moved too. Connections and kinds stay as they are.")
                                      .c_str(),
                                  L"Network Map", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES)
            return;
        Place(map, Arrange::All);
        Changed();
    }
    void AskAll() const {
        App& app = TheApp();
        size_t count = 0;
        for (const Device& d : app.map.devices) count += !d.lookup.empty() && !d.hidden && !d.host.empty() ? 1u : 0u;
        if (!app.snmp.Set()) return SetStatus("Set up the SNMP sign-in first, with SNMP...");
        const std::string what = app.snmp.version == 3 ? "They will all be asked with the SNMP user " + app.snmp.user + "."
                                                       : "The SNMP community will be sent, unprotected, to every one of them.";
        if (const InBox open; MessageBoxW(plugin::MainWindow(),
                        Utf8ToWide("Ask all " + std::to_string(count) + " hosts of the lookup list with SNMP at each refresh? " + what).c_str(), L"Network Map",
                        MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES)
            return;
        for (Device& d : app.map.devices)
            if (!d.lookup.empty() && !d.hidden && !d.host.empty()) d.snmp = true;
        Changed();
        StartRefresh();
    }

    // --- Menus

    // Looks at the device's ports first, unless that was done a moment ago: then the menu has them.
    void DeviceMenu(int id, POINT at) {
        const Device* d = TheApp().map.Find(id);
        if (!d) return;
        if (!d->host.empty() && !KnownPorts(*d)) {
            menuFor = id;
            menuAt = at;
            LookForPorts(*d);
            if (LookingForPorts()) {
                SetTimer(canvas, kPortsTimer, 40, nullptr);
                Update();
                return;
            }
            menuFor = 0;
        }
        ShowDeviceMenu(id, at);
    }
    void PortsTick() {
        if (LookingForPorts()) return;
        KillTimer(canvas, kPortsTimer);
        const int id = menuFor;
        menuFor = 0;
        Update();
        // Not over another tab or box, if the user has gone on to something else meanwhile.
        if (id && IsWindowVisible(canvas) && IsWindowEnabled(plugin::MainWindow())) ShowDeviceMenu(id, menuAt);
    }
    void ShowDeviceMenu(int id, POINT at) {
        Map& map = TheApp().map;
        const Device* found = map.Find(id);
        if (!found) return;
        const Device d = *found;
        Menu menu;
        const auto* open = KnownPorts(d);
        const std::vector<DevicePort> ports = PortsOf(open ? *map.Find(id) : d);
        for (const DevicePort& p : ports) {
            const auto named = d.portNames.find(p.port.port);
            const bool isNamed = named != d.portNames.end();
            const std::string text = "port " + (isNamed ? std::to_string(p.port.port) + " " + named->second : scan::PortText(p.port, Services()));
            for (const SavedPort& s : p.saved) {
                // What the plugin calls it, unless that is the device's name or has the port already.
                const std::string& called = s.choice.label;
                const bool says = !isNamed && !called.empty() && called != d.Name() && called != s.host && called.find(":" + std::to_string(p.port.port) + ")") == std::string::npos;
                menu.Add("Open in " + scan::PluginName(s.choice.plugin) + ": " + text + (says ? ", " + called : ""), [id, s] { OpenPort(id, s.choice, s.host); });
            }
            if (!p.saved.empty()) continue;
            const scan::Service* s = scan::FindService(Services(), p.port.port);
            scan::Choice choice;
            if (s && !s->plugin.empty()) choice = {s->plugin, p.port.port, "", s->https};
            else if (p.port.web == scan::Web::Http || p.port.web == scan::Web::Https) choice = {"webconsoles", p.port.port, "", p.port.web == scan::Web::Https};
            if (choice.plugin.empty()) menu.Add(text, nullptr, MF_GRAYED);
            else menu.Add("Open in " + scan::PluginName(choice.plugin) + ": " + text, [id, choice] { OpenPort(id, choice); });
        }
        if (open) {
            if (open->empty()) menu.Add("No open ports found", nullptr, MF_GRAYED);
            const HMENU with = menu.Sub("Open with");
            for (const scan::Choice& c : scan::Choices(*open, Services())) {
                const auto named = d.portNames.find(c.port);
                menu.Add(c.label + (named == d.portNames.end() ? "" : ", " + named->second), [id, c] { OpenPort(id, c); }, 0, with);
            }
            menu.Add("Look for open ports again (last " + WhenText(map.Find(id)->portsAt) + ")", [this, id, at] {
                if (const Device* now = TheApp().map.Find(id)) {
                    LookForPorts(*now);
                    menuFor = id;
                    menuAt = at;
                    SetTimer(canvas, kPortsTimer, 40, nullptr);
                    Update();
                }
            });
        }
        if (!ports.empty() || !d.portNames.empty()) menu.Add("Name ports...", [this, id] { NamePorts(id); });
        if (open || !ports.empty() || !d.portNames.empty()) menu.Line();
        menu.Add(d.host.empty() ? "Copy IP (not known)" : "Copy IP", [id] { CopyAddress(id); }, d.host.empty() ? MF_GRAYED : 0u);
        const TnHostApi* api = plugin::Host();
        if (char why[256]; !d.host.empty() && api->InvokePluginAction(api->host, "scanner", "available", "", why, sizeof(why))) {
            menu.Add("Port Scan...", [name = d.Name(), host = d.host] {
                const TnHostApi* now = plugin::Host();
                char error[512] = {};
                if (now->InvokePluginAction(now->host, "scanner", "scan", host.c_str(), error, sizeof(error))) return;
                LogError("Scanning the ports of " + name + " from the network map", error);
                SetStatus(name + " couldn't be scanned. " + error);
            });
        }
        menu.Line();
        const HMENU kinds = menu.Sub("Kind");
        for (const KindName& k : Kinds())
            menu.Add(k.label, [id, kind = k.kind] {
                if (Device* now = TheApp().map.Find(id)) {
                    now->kind = kind;
                    now->kindByHand = kind != Kind::Unknown;
                    SaveDetails(id);
                }
            }, k.kind == d.kind ? MF_CHECKED : 0u, kinds);
        menu.Add("Connect to...", [this, id] {
            connecting = id;
            Update();
            Draw();
        });
        std::vector<const Device*> joined;
        for (const Link& l : map.Shown())
            if (l.from == id || l.to == id) joined.push_back(map.Find(l.from == id ? l.to : l.from));
        if (!joined.empty()) {
            const HMENU edit = menu.Sub("Edit connection to");
            for (const Device* other : joined) menu.Add(other->Name(), [this, id, to = other->id] { EditConnection(id, to); }, 0, edit);
            const HMENU from = menu.Sub("Disconnect from");
            for (const Device* other : joined)
                menu.Add(other->Name(), [id, to = other->id] {
                    Disconnect(TheApp().map, id, to);
                    Changed();
                }, 0, from);
        }
        menu.Line();
        if (!d.host.empty())
            menu.Add("Ask with SNMP", [this, id] { ToggleSnmp(id); }, d.snmp ? MF_CHECKED : 0u);
        menu.Add("Edit...", [this, id] { EditDevice(id); });
        menu.Add(d.lookup.empty() && d.seen.empty() ? "Remove from the map" : "Hide", [this, id] { RemoveDevice(id); });
        Do(menu, at);
    }
    void ToggleSnmp(int id) const {
        Device* d = TheApp().map.Find(id);
        if (!d) return;
        d->snmp = !d->snmp;
        const std::string name = d->Name();
        if (!d->snmp) ForgetSource(TheApp().map, SnmpSource(id));
        TheApp().status = !TheApp().map.Find(id) || !TheApp().map.Find(id)->snmp ? name + " is no longer asked with SNMP."
                          : TheApp().snmp.Set()                                  ? "Choose Refresh to ask " + name + " with SNMP."
                                                                                 : "Set up the SNMP sign-in with SNMP..., then choose Refresh.";
        Changed();
    }
    void LinkMenu(const Link& l, POINT at) {
        Menu menu;
        menu.Add("Edit connection...", [this, l] { EditConnection(l.from, l.to); });
        menu.Add("Disconnect", [l] {
            Disconnect(TheApp().map, l.from, l.to);
            Changed();
        });
        Do(menu, at);
    }
    void CanvasMenu(POINT screen, const POINT* client) {
        Map& map = TheApp().map;
        Menu menu;
        const bool has = client != nullptr;
        const POINT where = has ? *client : POINT{};
        menu.Add("Add device...", [this, has, where] { AddDevice(has ? &where : nullptr); });
        const auto hidden = std::count_if(map.devices.begin(), map.devices.end(), [](const Device& d) { return d.hidden; });
        if (hidden)
            menu.Add("Show hidden devices (" + std::to_string(hidden) + ")", [] {
                for (Device& d : TheApp().map.devices) d.hidden = false;
                Place(TheApp().map, Arrange::Missing);
                Changed();
            });
        menu.Line();
        menu.Add("Ask all hosts with SNMP...", [this] { AskAll(); });
        menu.Add("Show clients that aren't in the host list", [] {
            TheApp().showClients = !TheApp().showClients;
            TheApp().status = std::string("Clients that aren't in the host list are ") + (TheApp().showClients ? "shown" : "left out") + " from the next refresh on.";
            Changed();
        }, TheApp().showClients ? MF_CHECKED : 0u);
        menu.Line();
        const HMENU legend = menu.Sub("Legend");
        for (int i = 0; i < 4; ++i)
            menu.Add(kCorners[i][1], [i] {
                TheApp().legend = i;
                Changed();
            }, i == TheApp().legend ? MF_CHECKED : 0u, legend);
        menu.Add("Fit the map to the window", [this] { FitNow(); });
        Do(menu, screen);
    }
    void Do(Menu& menu, POINT at) const {
        const HWND mine = canvas;
        const auto action = menu.Show(mine, at);
        if (action && IsWindow(mine)) action();  // the tab may have been closed while the menu was up
    }
    void FitNow() {
        fits = true;
        Draw();
    }

    // --- Keyboard and mouse

    void Choose(int id) {  // clicked, or Enter
        if (connecting && id && id != connecting) {
            const int from = connecting;
            connecting = 0;
            selected = id;
            Join(from, id);
            return;
        }
        Select(id);
    }

    // The nearest device in a direction, with those to the side of it counted as further.
    void Go(int dx, int dy) {
        const Map& map = TheApp().map;
        const Device* from = map.Find(selected);
        const Device* best = nullptr;
        double least = 0;
        for (const Device& d : map.devices) {
            if (d.hidden || d.id == selected) continue;
            double away = 0;
            if (from) {
                const double along = (d.x - from->x) * dx + (d.y - from->y) * dy, aside = std::abs((d.x - from->x) * dy) + std::abs((d.y - from->y) * dx);
                if (along <= 0) continue;
                away = along + aside * 2;
            } else {
                away = d.y * 10 + d.x;  // the first: at the top left
            }
            if (!best || away < least) {
                best = &d;
                least = away;
            }
        }
        if (!best) return;
        // Brought into view.
        const D2D1_SIZE_F size = Size();
        const double w = size.width / 2 / zoom - 60, h = size.height / 2 / zoom - 50;
        if (std::abs(best->x - middleX) > w || std::abs(best->y - middleY) > h) {
            middleX = best->x;
            middleY = best->y;
            fits = false;
        }
        Select(best->id);
    }
    void Nudge(int dx, int dy) {
        const Device* d = TheApp().map.Find(selected);
        if (!d) return;
        fits = false;
        Move(selected, d->x + dx * kStep, d->y + dy * kStep);
        Changed();
    }

    void EndDrag(bool keep) {
        const Drag was = drag;
        const int on = dropOn;
        drag = Drag::None;
        dropOn = 0;
        if (was == Drag::None) return;
        if (GetCapture() == canvas) ReleaseCapture();
        if (was == Drag::Device) {
            Device* d = TheApp().map.Find(selected);
            if (!d) return;
            if (!keep || on) {  // back to where it was
                d->x = wasX;
                d->y = wasY;
                d->placed = wasPlaced;
            }
            if (keep && on) return Join(selected, on);
            if (keep) Changed();
        }
        MapView::RedrawAll();
    }

    bool Key(WPARAM key) {
        const bool ctrl = GetKeyState(VK_CONTROL) < 0;
        const auto arrow = [&](int dx, int dy) { ctrl ? Nudge(dx, dy) : Go(dx, dy); };
        switch (key) {
            case VK_LEFT: arrow(-1, 0); return true;
            case VK_RIGHT: arrow(1, 0); return true;
            case VK_UP: arrow(0, -1); return true;
            case VK_DOWN: arrow(0, 1); return true;
            case VK_HOME: selected = 0; Go(1, 0); return true;
            case VK_ESCAPE:
                EndDrag(false);
                connecting = 0;
                menuFor = 0;
                Update();
                Draw();
                return true;
            case VK_RETURN:
                if (connecting) Choose(selected);
                else MenuKey();
                return true;
            case VK_DELETE: RemoveDevice(selected); return true;
            case VK_F2: EditDevice(selected); return true;
            case VK_F5: SendMessageW(window, WM_COMMAND, kIdRefresh, 0); return true;
            case VK_ADD: case VK_OEM_PLUS: Zoom(1.2, Centre()); return true;
            case VK_SUBTRACT: case VK_OEM_MINUS: Zoom(1 / 1.2, Centre()); return true;
            case '0': case VK_NUMPAD0: FitNow(); return true;
        }
        return false;
    }
    void MenuKey() {
        if (const Device* d = TheApp().map.Find(selected)) return DeviceMenu(d->id, ToScreen(d->x, d->y));
        POINT at = Centre();
        ClientToScreen(canvas, &at);
        CanvasMenu(at, nullptr);
    }

    LRESULT Canvas(UINT msg, WPARAM wParam, LPARAM lParam) {
        const POINT at{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        switch (msg) {
            case WM_GETDLGCODE: {
                const auto* m = reinterpret_cast<const MSG*>(lParam);
                return m && m->message == WM_KEYDOWN && m->wParam == VK_TAB ? DLGC_WANTARROWS : DLGC_WANTALLKEYS;
            }
            case WM_PAINT: Paint(); return 0;
            case WM_ERASEBKGND: return 1;
            case WM_SIZE:
                if (target) target->Resize(D2D1::SizeU(LOWORD(lParam), HIWORD(lParam)));
                Draw();
                return 0;
            case WM_SETFOCUS:
                ReadLookupList();  // another plugin may have added a host
                Draw();
                return 0;
            case WM_KILLFOCUS: Draw(); return 0;
            case WM_KEYDOWN:
                if (Key(wParam)) return 0;
                break;
            case WM_LBUTTONDOWN: {
                SetFocus(canvas);
                EndDrag(false);
                if (OnLegend(at)) return 0;
                const int id = DeviceAt(at);
                if (connecting) {
                    if (!id) connecting = 0;
                    Choose(id);
                    return 0;
                }
                Select(id);
                double x = 0, y = 0;
                ToMap(at, x, y);
                const Device* d = TheApp().map.Find(id);
                pressed = at;
                grabX = d ? x - d->x : x;
                grabY = d ? y - d->y : y;
                wasX = d ? d->x : 0;
                wasY = d ? d->y : 0;
                wasPlaced = d && d->placed;
                drag = Drag::Pressed;
                SetCapture(canvas);
                return 0;
            }
            case WM_MOUSEMOVE: {
                if (drag == Drag::None || !(wParam & MK_LBUTTON)) return 0;
                if (drag == Drag::Pressed) {
                    if (std::abs(at.x - pressed.x) < GetSystemMetrics(SM_CXDRAG) && std::abs(at.y - pressed.y) < GetSystemMetrics(SM_CYDRAG)) return 0;
                    fits = false;
                    drag = selected ? Drag::Device : Drag::Canvas;
                }
                double x = 0, y = 0;
                ToMap(at, x, y);
                if (drag == Drag::Canvas) {
                    middleX -= x - grabX;
                    middleY -= y - grabY;
                    Draw();
                } else {
                    Move(selected, x - grabX, y - grabY);
                    dropOn = DeviceAt(at, selected);
                    MapView::RedrawAll();
                }
                return 0;
            }
            case WM_LBUTTONUP: EndDrag(true); return 0;
            case WM_CAPTURECHANGED:
                if (reinterpret_cast<HWND>(lParam) != canvas) EndDrag(false);
                return 0;
            case WM_LBUTTONDBLCLK:
                if (OnLegend(at)) return 0;
                if (const int id = DeviceAt(at)) EditDevice(id);
                else if (Link l; LinkAt(at, l)) EditConnection(l.from, l.to);
                return 0;
            case WM_MOUSEWHEEL: {
                POINT over = at;
                ScreenToClient(canvas, &over);
                Zoom(std::pow(1.2, GET_WHEEL_DELTA_WPARAM(wParam) / 120.0), over);
                return 0;
            }
            case WM_CONTEXTMENU: {
                if (at.x == -1 && at.y == -1) {  // the menu key
                    MenuKey();
                    return 0;
                }
                SetFocus(canvas);
                POINT over = at;
                ScreenToClient(canvas, &over);
                if (OnLegend(over)) {
                    CanvasMenu(at, nullptr);
                    return 0;
                }
                const int id = DeviceAt(over);
                Select(id);
                if (id) DeviceMenu(id, at);
                else if (Link l; LinkAt(over, l)) LinkMenu(l, at);
                else CanvasMenu(at, &over);
                return 0;
            }
            case WM_TIMER:
                if (wParam == kPortsTimer) PortsTick();
                return 0;
        }
        return DefWindowProcW(canvas, msg, wParam, lParam);
    }

    LRESULT Window(UINT msg, WPARAM wParam, LPARAM lParam) {
        switch (msg) {
            case WM_CREATE: Build(); return 0;
            case WM_SIZE: Layout(); return 0;
            case WM_SETFOCUS: SetFocus(canvas); return 0;
            case WM_SHOWWINDOW:
                if (wParam) ReadLookupList();
                break;
            case WM_DPICHANGED:
            case WM_DPICHANGED_AFTERPARENT:
                if (msg == WM_DPICHANGED) {
                    const RECT* r = reinterpret_cast<const RECT*>(lParam);
                    SetWindowPos(window, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
                }
                DropTarget();
                MakeFont();
                Layout();
                return 0;
            case WM_ERASEBKGND: {
                RECT rc{};
                GetClientRect(window, &rc);
                FillRect(reinterpret_cast<HDC>(wParam), &rc, bar);
                return 1;
            }
            case WM_CTLCOLORSTATIC:
                SetTextColor(reinterpret_cast<HDC>(wParam), Gdi(colours.text));
                SetBkColor(reinterpret_cast<HDC>(wParam), Gdi(colours.bar));
                return reinterpret_cast<LRESULT>(bar);
            case WM_CTLCOLORBTN: return reinterpret_cast<LRESULT>(bar);
            case WM_COMMAND:
                switch (LOWORD(wParam)) {
                    case kIdRefresh: TheApp().refreshing ? StopRefresh() : StartRefresh(); return 0;
                    case kIdAdd: AddDevice(nullptr); return 0;
                    case kIdArrange: ArrangeAll(); return 0;
                    case kIdFit: FitNow(); return 0;
                    case kIdControllers: EditControllers(plugin::MainWindow()); return 0;
                    case kIdSnmp: EditSnmp(plugin::MainWindow()); return 0;
                    case IDHELP: OpenHelp(HelpAt{"How to use each function"}); return 0;
                }
                break;
        }
        return DefWindowProcW(window, msg, wParam, lParam);
    }
};

namespace {

std::set<MapView::State*> g_views;

// A window procedure of a State's: the one its creation parameter names.
template <HWND MapView::State::*Which, LRESULT (MapView::State::*Handle)(UINT, WPARAM, LPARAM)>
LRESULT Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_NCCREATE) {
        auto* made = static_cast<MapView::State*>(reinterpret_cast<const CREATESTRUCTW*>(lParam)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(made));
        made->*Which = hwnd;
    }
    auto* self = reinterpret_cast<MapView::State*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? (self->*Handle)(msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool RegisterClasses() {
    WNDCLASSEXW wc{sizeof(wc)};
    if (GetClassInfoExW(plugin::Module(), kClass, &wc)) return true;
    wc = WNDCLASSEXW{sizeof(wc)};
    wc.hInstance = plugin::Module();
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpfnWndProc = GuardedWindowProc<Proc<&MapView::State::window, &MapView::State::Window>>;
    wc.lpszClassName = kClass;
    if (!RegisterClassExW(&wc)) return false;
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = GuardedWindowProc<Proc<&MapView::State::canvas, &MapView::State::Canvas>>;
    wc.lpszClassName = kCanvasClass;
    return RegisterClassExW(&wc) != 0;
}

}  // namespace

bool MapView::Create(HWND owner, std::string& error) {
    auto state = std::make_unique<State>();
    RECT around{100, 100, 1000, 700};
    if (owner) GetWindowRect(owner, &around);
    if (!RegisterClasses() ||
        !CreateWindowExW(WS_EX_CONTROLPARENT, kClass, L"Network Map", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, around.left + 40, around.top + 40, 900, 620,
                         owner, nullptr, plugin::Module(), state.get())) {
        error = "The map's window couldn't be made: " + WideToUtf8(LastErrorMessage());
        return false;
    }
    state_ = state.release();
    g_views.insert(state_);
    plugin::Host()->AddDialog(plugin::Host()->host, state_->window);  // Tab goes from button to button and to the map
    return true;
}

MapView::~MapView() {
    if (!state_) return;
    g_views.erase(state_);
    if (state_->window) {
        if (plugin::Host()) plugin::Host()->RemoveDialog(plugin::Host()->host, state_->window);
        // From here on, the windows are on their own: nothing of the State is used while they go.
        const HWND window = state_->window;
        for (const HWND h : {state_->canvas, window}) SetWindowLongPtrW(h, GWLP_USERDATA, 0);
        DestroyWindow(window);
    }
    state_->Free();
    delete state_;
}

HWND MapView::window() const { return state_ ? state_->window : nullptr; }

void MapView::RedrawAll() {
    for (State* s : g_views) {
        if (const Colours now = TheColours(); now.background != s->colours.background || now.text != s->colours.text) s->ApplyTheme();
        s->Update();
        s->Draw();
    }
}

void MapView::UnregisterWindowClasses() {
    UnregisterClassW(kClass, plugin::Module());
    UnregisterClassW(kCanvasClass, plugin::Module());
}

}  // namespace tn::netmap
