// Portable unit tests for Terminal, Json, Config, PaneSession, and Workspace.
// Build on any platform:  cmake -B build -DTERMINOUS_TESTS_ONLY=ON && cmake --build build && ctest --test-dir build
#include <chrono>
#include <cstdio>
#include <map>
#include <string>
#include <thread>

#include "../src/Config.h"
#include "../src/Json.h"
#include "../src/Session.h"
#include "../src/Telnet.h"
#include "../src/Terminal.h"
#include "../src/Tunnels.h"
#include "../src/Utf.h"
#include "../src/Workspace.h"

#ifdef _WIN32
#include <winsock2.h>
#pragma comment(lib, "ws2_32.lib")
#endif

using namespace tn;

static int g_failures = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
            ++g_failures;                                                        \
        }                                                                        \
    } while (0)

static std::string Row(const Terminal& t, int y) {
    std::string s;
    for (char32_t c : t.LineText(t.screenTop() + y)) AppendUtf8(s, c);
    return s;
}

static void TestBasicPrint() {
    Terminal t(10, 3);
    t.Feed("hello\r\nworld");
    CHECK(Row(t, 0) == "hello");
    CHECK(Row(t, 1) == "world");
    CHECK(t.cursorX() == 5 && t.cursorY() == 1);
}

static void TestWrapAndScroll() {
    Terminal t(5, 2, 100);
    t.Feed("abcdefgh");
    CHECK(Row(t, 0) == "abcde");
    CHECK(Row(t, 1) == "fgh");
    t.Feed("\r\nxyz");
    CHECK(Row(t, 0) == "fgh");
    CHECK(Row(t, 1) == "xyz");
    CHECK(t.lineCount() == 3);
    std::string all;
    for (char32_t c : t.GetAllText()) AppendUtf8(all, c);
    CHECK(all == "abcdefgh\r\nxyz");
}

static void TestCursorAndErase() {
    Terminal t(10, 3);
    t.Feed("1234567890\x1b[1;4H\x1b[K");
    CHECK(Row(t, 0) == "123");
    t.Feed("\x1b[2J\x1b[2;2HX");
    CHECK(Row(t, 0).empty());
    CHECK(Row(t, 1) == " X");
}

static void TestSgr() {
    Terminal t(10, 2);
    t.Feed("\x1b[1;31mR\x1b[38;2;1;2;3mT\x1b[0mN");
    const Line& l = t.GetLine(t.screenTop());
    CHECK((l.cells[0].attrs & kBold) != 0);
    CHECK(l.cells[0].fg == PaletteColor(1));
    CHECK(l.cells[1].fg == RgbColor(1, 2, 3));
    CHECK(l.cells[2].fg == kDefaultColor && l.cells[2].attrs == 0);
}

static void TestPrivateSequences() {
    Terminal t(10, 4);
    std::string response;
    t.onResponse = [&](const std::string& s) { response += s; };
    t.Feed("\x1b[>4;2m\x1b[?4m\x1b[?1m\x1b[0%mA");  // keyboard modes and queries, not styles
    CHECK(t.GetLine(t.screenTop()).cells[0].attrs == 0);
    t.Feed("\x1b[4mB");
    CHECK((t.GetLine(t.screenTop()).cells[1].attrs & kUnderline) != 0);
    t.Feed("\x1b[m\x1b[?2;3r\x1b[?9c\x1b[?3X\x1b[?5P");  // must not move the cursor, answer or erase
    CHECK(t.cursorX() == 2 && t.cursorY() == 0 && response.empty());
    CHECK(Row(t, 0) == "AB");
    t.Feed("\x1b[6n\x1b[?6n");
    CHECK(response == "\x1b[1;3R\x1b[?1;3R");
    t.Feed("\x1b[?25l");
    CHECK(!t.cursorVisible());
    t.Feed("\x1b[?25h\x1b[?2J");
    CHECK(t.cursorVisible() && Row(t, 0).empty());
}

static void TestSgrSubParameters() {
    Terminal t(40, 2);  // wide enough for every column checked below
    auto attrs = [&](int col) { return t.GetLine(t.screenTop()).cells[static_cast<size_t>(col)].attrs; };
    auto fg = [&](int col) { return t.GetLine(t.screenTop()).cells[static_cast<size_t>(col)].fg; };
    auto bg = [&](int col) { return t.GetLine(t.screenTop()).cells[static_cast<size_t>(col)].bg; };
    t.Feed("\x1b[4:3mA\x1b[4:0mB\x1b[4:2mC\x1b[24mD\x1b[21mE\x1b[4mF\x1b[0m");
    CHECK(attrs(0) == kCurlyUnderline);  // and not italic (3)
    CHECK(attrs(1) == 0 && attrs(2) == kDoubleUnderline && attrs(3) == 0);
    CHECK(attrs(4) == kDoubleUnderline && attrs(5) == kUnderline);
    t.Feed("\x1b[38:2::1:2:3mG\x1b[38:2:4:5:6mH\x1b[48:5:9mI\x1b[38:5:200;1mJ\x1b[0m");
    CHECK(fg(6) == RgbColor(1, 2, 3) && fg(7) == RgbColor(4, 5, 6) && bg(8) == PaletteColor(9));
    CHECK(fg(9) == PaletteColor(200) && attrs(9) == kBold);
    t.Feed("\x1b[58:2::9:9:9;3mK\x1b[0;58;5;1;9mL\x1b[0;59;38;2;7;8;9mM\x1b[0m");  // underline colours don't touch other styles
    CHECK(attrs(10) == kItalic && attrs(11) == kStrike && fg(12) == RgbColor(7, 8, 9) && attrs(12) == 0);
    auto ul = [&](int col) { return t.GetLine(t.screenTop()).cells[static_cast<size_t>(col)].underline; };
    CHECK(ul(10) == RgbColor(9, 9, 9) && ul(11) == PaletteColor(1) && ul(12) == kDefaultColor);
    t.Feed("\x1b[1:2:3;4:9mN\x1b[38:2mO\x1b[:4mP\x1b[0m");  // odd forms do no harm
    CHECK(attrs(13) == kUnderline);  // an unknown style is a single underline
    t.Feed("\x1b[4:4mQ\x1b[4:5mR\x1b[4:3;4mS\x1b[4:5;24mT\x1b[21;4:4mU\x1b[0m");
    CHECK(attrs(16) == kDottedUnderline && attrs(17) == kDashedUnderline && attrs(18) == kUnderline);
    CHECK(attrs(19) == 0 && attrs(20) == kDottedUnderline);  // one style at a time
    t.Feed("\x1b[4;58:5:2mV\x1b[58:2:0:10:20:30mW\x1b[59mX\x1b[58;2;1;2;3mY\x1b[0mZ");
    CHECK(ul(21) == PaletteColor(2) && ul(22) == RgbColor(10, 20, 30) && ul(23) == kDefaultColor);
    CHECK(ul(24) == RgbColor(1, 2, 3) && ul(25) == kDefaultColor && attrs(24) == kUnderline);
    CHECK(fg(24) == kDefaultColor);  // the text keeps its own colour
}

static void TestPacedWriter() {
    using Clock = std::chrono::steady_clock;
    std::mutex m;
    std::vector<std::pair<std::string, Clock::time_point>> sent;
    auto sink = [&](const char* p, size_t n) {
        std::lock_guard<std::mutex> lock(m);
        sent.push_back({std::string(p, n), Clock::now()});
        return true;
    };
    auto waitFor = [&](size_t count) {
        for (int i = 0; i < 300; ++i) {
            {
                std::lock_guard<std::mutex> lock(m);
                if (sent.size() >= count) return true;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return false;
    };
    {  // Without delays, text goes in one piece.
        PacedWriter w;
        w.Start(sink, 0, 0);
        w.Write("hello");
        CHECK(waitFor(1) && sent[0].first == "hello");
    }
    sent.clear();
    {  // With them, the caller isn't held up, and the pauses are kept.
        PacedWriter w;
        w.Start(sink, 20, 100);
        const auto t0 = Clock::now();
        w.Write("ab\rc");
        CHECK(Clock::now() - t0 < std::chrono::milliseconds(15));
        CHECK(waitFor(4));
        std::string all;
        for (const auto& s : sent) all += s.first;
        CHECK(all == "ab\rc");
        CHECK(sent[1].second - sent[0].second >= std::chrono::milliseconds(18));
        CHECK(sent[3].second - sent[2].second >= std::chrono::milliseconds(110));
    }
    sent.clear();
    {  // Stopping drops what is still waiting, at once, even in the middle of a long pause.
        PacedWriter w;
        w.Start(sink, 5000, 0);
        w.Write("xyz");
        CHECK(waitFor(1));
        const auto t0 = Clock::now();
        w.Stop();
        CHECK(Clock::now() - t0 < std::chrono::milliseconds(500) && sent.size() == 1);
        w.Write("ignored");
    }
    {  // A sink that is stuck is cancelled.
        std::atomic<bool> release{false};
        PacedWriter w;
        w.Start([&](const char*, size_t) { while (!release) std::this_thread::sleep_for(std::chrono::milliseconds(5)); return false; }, 0, 0);
        w.Write("x");
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        int calls = 0;
        w.Stop([&](std::thread&) { ++calls; release = true; });
        CHECK(calls >= 1);
    }
}

static void TestAltScreen() {
    Terminal t(10, 2);
    t.Feed("main");
    t.Feed("\x1b[?1049h");
    CHECK(t.altScreen());
    CHECK(Row(t, 0).empty());
    t.Feed("alt");
    t.Feed("\x1b[?1049l");
    CHECK(Row(t, 0) == "main");
}

static void TestOscAndMarks() {
    Terminal t(20, 3);
    std::string title;
    t.onTitle = [&](const std::string& s) { title = s; };
    t.Feed("\x1b]0;My Title\x07");
    CHECK(title == "My Title");
    t.Feed("\x1b]133;A\x07$ \x1b]133;B\x07ls\r\n\x1b]133;C\x07out\r\n\x1b]133;D;2\x07");
    CHECK(t.commandMarks().size() == 1);
    CHECK(t.commandMarks()[0].exitCode == 2);
    t.Feed("\x1b]9;9;\"C:\\Users\\me\"\x1b\\");
    CHECK(t.workingDirectory() == "C:\\Users\\me");
}

static void TestDsr() {
    Terminal t(10, 5);
    std::string resp;
    t.onResponse = [&](const std::string& s) { resp = s; };
    t.Feed("\x1b[3;4H\x1b[6n");
    CHECK(resp == "\x1b[3;4R");
}

static void TestWideAndSearch() {
    Terminal t(10, 2);
    t.Feed("a\xE4\xB8\xAD" "b");  // a 中 b
    const Line& l = t.GetLine(t.screenTop());
    CHECK((l.cells[1].attrs & kWide) != 0);
    CHECK((l.cells[2].attrs & kWideSpacer) != 0);
    CHECK(l.cells[3].ch == U'b');
    auto m = t.Search(U"B", false);
    CHECK(m.size() == 1 && m[0].col == 3);
    CHECK(t.Search(U"B", true).empty());
}

static void TestScrollRegion() {
    Terminal t(5, 4, 100);
    t.Feed("1\r\n2\r\n3\r\n4");
    t.Feed("\x1b[2;3r\x1b[3;1H\n");
    CHECK(Row(t, 0) == "1");
    CHECK(Row(t, 1) == "3");
    CHECK(Row(t, 2).empty());
    CHECK(Row(t, 3) == "4");
}

static void TestResize() {
    Terminal t(10, 4, 100);
    t.Feed("a\r\nb\r\nc\r\nd");
    t.Resize(8, 2);
    CHECK(Row(t, 0) == "c");
    CHECK(Row(t, 1) == "d");
    t.Resize(8, 4);
    CHECK(Row(t, 0) == "a");
    CHECK(t.cursorY() == 3);
}

static void TestJson() {
    Json j;
    std::string err;
    bool ok = Json::Parse(R"({
        // comment
        "name": "x", "n": 3, "arr": [1, true, null, "s\u00e9",], /* block */
        "obj": {"k": -1.5e2},
    })", j, &err);
    CHECK(ok);
    CHECK(j["name"].asString() == "x");
    CHECK(j["n"].asInt() == 3);
    CHECK(j["arr"].size() == 4);
    CHECK(j["arr"].at(3).asString() == "s\xC3\xA9");
    CHECK(j["obj"]["k"].asNumber() == -150);
    CHECK(j["missing"]["deep"].isNull());
    Json round;
    CHECK(Json::Parse(j.Dump(), round));
    CHECK(round["obj"]["k"].asNumber() == -150);
    Json bad;
    CHECK(!Json::Parse("{\"a\": }", bad));
}

static void TestParseColor() {
    const uint32_t def = 0xABCDEF;
    CHECK(ParseColor("#123456", def) == 0x123456);
    CHECK(ParseColor("#FfA0b9", def) == 0xFFA0B9);
    CHECK(ParseColor("#f0a", def) == 0xFF00AA);
    CHECK(ParseColor("#000", def) == 0);
    for (const char* bad : {"", "#", "123456", "#12", "#12345", "#1234567", "#12zz99", "#1g2", "#-12345", "#+12345",
                            "# 12345", "#0x1234", "#zzzzzz"}) {
        CHECK(ParseColor(bad, def) == def);
    }
}

static void TestConfigInheritanceAndConflicts() {
    Json root;
    bool ok = Json::Parse(R"({
        "defaults": { "fontFace": "Cascadia Code", "fontSize": 13 },
        "profiles": [
            { "name": "Base", "commandline": "cmd.exe", "environment": { "A": "1" } },
            { "name": "Child", "inherits": "Base", "environment": { "B": "2" }, "tabColor": "#123456" }
        ],
        "keybindings": {
            "newTab": "ctrl+shift+p" // collides with commandPalette
        }
    })", root);
    CHECK(ok);
    Settings s = ParseSettings(root);
    const Profile* child = s.FindProfile("Child");
    CHECK(child != nullptr);
    CHECK(child->commandLine == "cmd.exe");
    CHECK(child->fontFace == "Cascadia Code");
    CHECK(child->fontSize == 13);
    CHECK(child->hasTabColor && child->tabColor == 0x123456);
    CHECK(child->environment.size() == 2);
    CHECK(!s.warnings.empty());  // conflict between newTab and commandPalette detected
}

static void TestHotkeySettings() {
    Json root;
    CHECK(Json::Parse("{}", root));
    CHECK(ParseSettings(root).tabSwitchMods == (kModCtrl | kModAlt));
    CHECK(ParseSettings(root).globalHotkey == (KeyChord{kModCtrl | kModAlt, 0xC0}));

    CHECK(Json::Parse(R"({"tabSwitchModifier": "none", "globalHotkey": "win+~"})", root));
    CHECK(ParseSettings(root).tabSwitchMods == 0);
    CHECK(ParseSettings(root).globalHotkey == (KeyChord{kModWin, 0xC0}));

    CHECK(Json::Parse(R"({"tabSwitchModifier": "win+shift", "keybindings": {"find": "win+shift+f3"}})", root));
    Settings s = ParseSettings(root);
    CHECK(s.tabSwitchMods == (kModWin | kModShift));
    CHECK(!s.warnings.empty());  // "find" overlaps tab switching
}

static void TestSections() {
    auto make = [](const char* name, const char* cmd, const char* kind = "local") {
        Profile p;
        p.name = name;
        p.commandLine = cmd;
        p.kind = kind;
        return p;
    };
    CHECK(SectionNameFor(make("a", "powershell.exe -NoLogo")) == "PowerShell");
    CHECK(SectionNameFor(make("b", "\"C:\\Program Files\\PowerShell\\7\\pwsh.exe\" -NoLogo")) == "PowerShell");
    CHECK(SectionNameFor(make("c", "C:\\Program Files\\PowerShell\\7\\PWSH.EXE -NoLogo")) == "PowerShell");
    CHECK(SectionNameFor(make("d", "")) == "PowerShell");  // the default shell
    CHECK(SectionNameFor(make("e", "cmd /k dev.bat")) == "Command Prompt");
    CHECK(SectionNameFor(make("f", "\"C:\\Program Files\\Git\\bin\\bash.exe\" --login -i")) == "Git Bash");
    CHECK(SectionNameFor(make("g", "wsl.exe -d Ubuntu", "wsl")) == "WSL");
    CHECK(SectionNameFor(make("h", "ssh.exe host", "ssh")) == "SSH");
    CHECK(SectionNameFor(make("i", "", "serial")) == "Serial");
    CHECK(SectionNameFor(make("Python", "python.exe")) == "Python");

    // The built-in sections are present, in order, with nothing installed or open.
    std::vector<std::unique_ptr<Tab>> tabs;
    auto none = BuildSections({}, tabs);
    CHECK(none.size() == 7);
    CHECK(none[0].name == "PowerShell" && none[1].name == "Command Prompt" && none[4].name == "Serial" &&
          none[5].name == "Telnet" && none[6].name == "SSH");

    std::vector<Profile> profiles = {make("Python", "python.exe"), make("Windows PowerShell", "powershell.exe"),
                                     make("Command Prompt", "cmd.exe"), make("PowerShell 7", "pwsh.exe"),
                                     make("Hidden", "hidden.exe")};
    profiles[4].hidden = true;
    tabs.push_back(std::make_unique<Tab>());
    tabs.back()->section = "Removed";
    auto s = BuildSections(profiles, tabs);
    CHECK(s.size() == 9);
    CHECK((s[0].profiles == std::vector<size_t>{1, 3}));
    CHECK((s[1].profiles == std::vector<size_t>{2}));
    CHECK(s[7].name == "Python" && s[8].name == "Removed");
}

static void TestHiddenSections() {
    std::vector<std::unique_ptr<Tab>> tabs;
    auto names = [&](const std::vector<std::string>& order, const std::vector<std::string>& hidden) {
        std::string s;
        for (const auto& section : BuildSections({}, tabs, order, hidden)) s += (section.hidden ? "-" : "") + section.name + ";";
        return s;
    };
    CHECK(names({}, {"Git Bash", "Serial", "Telnet", "Nonsense"}) == "PowerShell;Command Prompt;WSL;SSH;");
    CHECK(names({"SSH", "WSL"}, {"PowerShell", "Serial"}) == "SSH;WSL;Command Prompt;Git Bash;Telnet;");
    // One with open sessions can still be reached, after the others, so that their keys don't change.
    tabs.push_back(std::make_unique<Tab>());
    tabs.back()->section = "Git Bash";
    CHECK(names({}, {"Git Bash", "Serial", "Telnet"}) == "PowerShell;Command Prompt;WSL;SSH;-Git Bash;");
    tabs.clear();
    const std::vector<std::string> all = {"PowerShell", "Command Prompt", "Git Bash", "WSL", "Serial", "Telnet", "SSH"};
    CHECK(BuildSections({}, tabs, {}, all).size() == 7);  // hiding everything hides nothing
    Json root;
    CHECK(Json::Parse(R"({"hiddenSections": ["SSH", "Serial"]})", root));
    CHECK((ParseSettings(root).hiddenSections == std::vector<std::string>{"SSH", "Serial"}));
}

static void TestShortcutSettings() {
    // Every default is valid, unique, described, and survives being saved.
    std::map<KeyChord, std::string> seen;
    Json keys = Json::MakeObject(), root = Json::MakeObject();
    for (const auto& info : ShortcutList()) {
        KeyChord chord, again;
        CHECK(ParseKeyChord(info.chord, chord) && ValidateShortcut(chord, false).empty());
        CHECK(seen.emplace(chord, info.action).second && info.label[0] != 0);
        CHECK(ParseKeyChord(KeyChordToConfig(chord), again) && again == chord);
        keys.set(info.action, KeyChordToConfig(chord));
    }
    root.set("keybindings", keys);
    CHECK(ParseSettings(root).keybindings == ParseSettings(Json::MakeObject()).keybindings);
    CHECK(ParseSettings(root).keybindings.size() == ShortcutList().size());

    // Cleared and changed ones.
    keys.set("find", "none");
    keys.set("copy", KeyChordToConfig(KeyChord{kModCtrl | kModAlt | kModShift, 0x7B}));
    root.set("keybindings", keys);
    root.set("globalHotkey", "none");
    root.set("settingsHotkey", "");
    root.set("tabSwitchModifier", ModsToConfig(kModCtrl | kModShift));
    Settings s = ParseSettings(root);
    CHECK(s.keybindings.count("find") == 0 && s.keybindings["copy"] == (KeyChord{kModCtrl | kModAlt | kModShift, 0x7B}));
    CHECK(!s.globalHotkey.valid() && !s.settingsHotkey.valid() && s.warnings.empty());
    CHECK(s.tabSwitchMods == (kModCtrl | kModShift));
    for (int m = 0; m < 16; ++m) {
        root.set("tabSwitchModifier", ModsToConfig(static_cast<uint8_t>(m)));
        CHECK(ParseSettings(root).tabSwitchMods == m);
    }
    CHECK(KeyChordToConfig(KeyChord()) == "none");

    auto ok = [](uint8_t mods, unsigned vk, bool everywhere) { return ValidateShortcut(KeyChord{mods, vk}, everywhere).empty(); };
    CHECK(ok(kModCtrl, 'K', true) && ok(kModWin, 0xC0, true) && ok(kModAlt | kModShift, 0x25, false));
    CHECK(!ok(0, 'K', false) && !ok(kModShift, 'K', false) && !ok(0, 0x25, false));  // needed for typing
    CHECK(ok(0, 0x70, false) && ok(kModShift, 0x21, false) && !ok(0, 0x70, true) && !ok(kModShift, 0x21, true));
    CHECK(!ok(kModCtrl, 0, false) && !ok(kModCtrl, 0x60, false) && !ok(kModCtrl, 0xFF, false));  // no name to save

    Json list = Json::MakeArray(), item = Json::MakeObject();
    item.set("a", 1);
    list.push(item);
    const std::string text = SetTopLevelJson("{\"k\": 0, // note\n \"z\": 1}", "k", list);
    CHECK(text == "{\"k\": [\n    {\n      \"a\": 1\n    }\n  ], // note\n \"z\": 1}");
}

static void TestWslTitles() {
    Profile p;
    p.name = "Ubuntu (WSL)";
    p.kind = "wsl";
    auto distro = [&](const char* cmd) {
        p.commandLine = cmd;
        return WslDistroName(p);
    };
    CHECK(distro("wsl.exe -d Ubuntu-24.04 --cd ~") == "Ubuntu-24.04");
    CHECK(distro("wsl.exe --cd ~ --distribution Debian") == "Debian");
    CHECK(distro("wsl --distribution=Alpine") == "Alpine");
    CHECK(distro("\"C:/Windows/System32/wsl.exe\" -d \"My Distro\"") == "My Distro");
    CHECK(distro("wsl.exe --cd ~") == "Ubuntu");             // from the profile's name
    CHECK(distro("wsl.exe -e grep -d skip x") == "Ubuntu");  // not an option of wsl itself
    CHECK(distro("wsl.exe -d") == "Ubuntu");
    CHECK(distro("") == "Ubuntu");

    p.commandLine = "wsl.exe -d kali-linux --cd ~";
    auto pane = std::make_shared<PaneSession>(1, p, 80, 24, 100, std::vector<Trigger>{}, "");
    pane->terminal().Feed("\x1b]0;user@host: ~\x07");
    Tab tab;
    tab.activePane = pane.get();
    CHECK(tab.EffectiveTitle() == "kali-linux");
    tab.title = "Work";  // a name the user gave it wins
    CHECK(tab.EffectiveTitle() == "Work");

    Profile cmd;
    cmd.name = "Command Prompt";
    cmd.commandLine = "cmd.exe";
    auto other = std::make_shared<PaneSession>(2, cmd, 80, 24, 100, std::vector<Trigger>{}, "");
    other->terminal().Feed("\x1b]0;a title\x07");
    Tab local;
    local.activePane = other.get();
    CHECK(local.EffectiveTitle() == "a title");  // other sections are unchanged

    // PowerShell's title is its path, so its tabs are named after the version instead.
    Profile ps;
    ps.name = "Windows PowerShell (x86)";
    ps.commandLine = "\"C:\\Windows\\SysWOW64\\WindowsPowerShell\\v1.0\\powershell.exe\" -NoLogo";
    auto shell = std::make_shared<PaneSession>(3, ps, 80, 24, 100, std::vector<Trigger>{}, "");
    shell->terminal().Feed("\x1b]0;C:\\Windows\\SysWOW64\\WindowsPowerShell\\v1.0\\powershell.exe\x07");
    Tab psTab;
    psTab.activePane = shell.get();
    CHECK(psTab.EffectiveTitle() == "Windows PowerShell (x86)");
}

static void TestTabNumbers() {
    std::vector<std::shared_ptr<PaneSession>> panes;
    std::vector<std::unique_ptr<Tab>> tabs;
    auto open = [&](const std::string& distro) {
        Profile p;
        p.name = distro + " (WSL)";
        p.kind = "wsl";
        p.commandLine = "wsl.exe -d " + distro;
        panes.push_back(std::make_shared<PaneSession>(panes.size() + 1, p, 80, 24, 100, std::vector<Trigger>{}, ""));
        tabs.push_back(std::make_unique<Tab>());
        tabs.back()->activePane = panes.back().get();
    };
    auto titles = [&] {
        NumberTabs(tabs);
        std::string s;
        for (const auto& t : tabs) s += t->EffectiveTitle() + ";";
        return s;
    };
    open("Ubuntu");
    open("Fedora");
    CHECK(titles() == "Ubuntu;Fedora;");
    open("Ubuntu");
    open("Ubuntu");
    CHECK(titles() == "Ubuntu (1);Fedora;Ubuntu (2);Ubuntu (3);");
    tabs.erase(tabs.begin() + 2);  // the others keep their numbers
    CHECK(titles() == "Ubuntu (1);Fedora;Ubuntu (3);");
    open("Ubuntu");  // takes the free one
    CHECK(titles() == "Ubuntu (1);Fedora;Ubuntu (3);Ubuntu (2);");
    tabs[2]->title = "Work";  // named by the user, so no longer sharing
    CHECK(titles() == "Ubuntu (1);Fedora;Work;Ubuntu (2);");
    tabs[0]->title = "Home";
    CHECK(titles() == "Home;Fedora;Work;Ubuntu;");
    tabs[0]->title.clear();
    CHECK(titles() == "Ubuntu (1);Fedora;Work;Ubuntu (2);");

    // Hosts are named and numbered too, whatever title the other end sets.
    tabs.clear();
    auto openHost = [&](HostProtocol protocol, const char* name) {
        Host h;
        h.protocol = protocol;
        h.name = name;
        h.host = "10.0.0.1";
        panes.push_back(std::make_shared<PaneSession>(panes.size() + 1, ProfileForHost(h), 80, 24, 100,
                                                      std::vector<Trigger>{}, ""));
        panes.back()->terminal().Feed("\x1b]0;user@box: ~\x07");
        tabs.push_back(std::make_unique<Tab>());
        tabs.back()->activePane = panes.back().get();
    };
    openHost(HostProtocol::Ssh, "Web");
    openHost(HostProtocol::Telnet, "Web");
    openHost(HostProtocol::Ssh, "Mail");
    CHECK(titles() == "Web;Web;Mail;");  // different sections, so not duplicates
    openHost(HostProtocol::Ssh, "Web");
    openHost(HostProtocol::Telnet, "Web");
    CHECK(titles() == "Web (1);Web (1);Mail;Web (2);Web (2);");
    Profile custom;
    custom.name = "Jump box";
    custom.kind = "ssh";
    custom.commandLine = "ssh.exe me@jump";
    CHECK(ConnectionName(custom) == "Jump box");
    custom.kind = "local";
    custom.commandLine = "cmd.exe";
    CHECK(ConnectionName(custom).empty());
    tabs.clear();
    NumberTabs(tabs);
}

static void TestSectionOrderAndSettingsEdits() {
    std::vector<std::unique_ptr<Tab>> tabs;
    auto s = BuildSections({}, tabs, {"Serial", "Unknown", "Command Prompt"});
    CHECK(s.size() == 7);
    CHECK(s[0].name == "Serial" && s[1].name == "Command Prompt" && s[2].name == "PowerShell" && s[6].name == "SSH");

    Json root;
    CHECK(Json::Parse(R"({"tabBarMonitor": "pointer", "sectionOrder": ["SSH", "WSL"]})", root));
    Settings cfg = ParseSettings(root);
    CHECK(cfg.tabBarMonitor == BarMonitor::Pointer);
    CHECK((cfg.sectionOrder == std::vector<std::string>{"SSH", "WSL"}));
    CHECK(cfg.settingsHotkey == (KeyChord{kModCtrl | kModAlt, 0x20}));

    Json order = Json::MakeArray();
    order.push("a");
    order.push("b");
    // Replaces values in place, keeping comments and ignoring nested, commented-out and quoted look-alikes.
    std::string text = "// top\n{\n  /* \"k\": 0 */ \"n\": {\"k\": 1, \"s\": \"}\\\"k\\\": 2\"}, // \"k\": 3\n  \"k\" : [1, {\"x\": 2}] // end\n}\n";
    CHECK(SetTopLevelJson(text, "k", order) ==
          "// top\n{\n  /* \"k\": 0 */ \"n\": {\"k\": 1, \"s\": \"}\\\"k\\\": 2\"}, // \"k\": 3\n  \"k\" : [\"a\",\"b\"] // end\n}\n");
    CHECK(SetTopLevelJson("{\"a\":true,\"b\":1}", "a", Json(false)) == "{\"a\":false,\"b\":1}");
    CHECK(SetTopLevelJson("{\"b\":1,}", "b", Json(2)) == "{\"b\":2,}");
    CHECK(Json(62.3).Dump(0) == "62.3" && Json(0.1).Dump(0) == "0.1" && Json(-1.5e-7).Dump(0) == "-1.5e-07");
    for (double v : {62.3, 70.0, 1.0 / 3.0, 12345.6789, 1e300}) {
        Json back;
        CHECK(Json::Parse(Json(v).Dump(0), back) && back.asNumber() == v);
    }
    Json sizes;
    CHECK(Json::Parse(R"({"panelWidthPercent": 62.37, "panelHeightPercent": 7})", sizes));
    CHECK(ParseSettings(sizes).panelWidthPercent == 62.37 && ParseSettings(sizes).panelHeightPercent == 15.0);
    CHECK(SetTopLevelJson("{}", "a", Json(true)) == "{\n  \"a\": true\n}");
    CHECK(SetTopLevelJson("{\"b\":1}", "a", Json("x")) == "{\n  \"a\": \"x\",\"b\":1}");
    for (const char* bad : {"", "[]", "{\"a\"", "{\"a\":", "{\"a", "/*"}) SetTopLevelJson(bad, "k", order);  // no crash
}

static void TestWorkspaceSplitsAndNavigation() {
    Profile prof;
    prof.name = "TestShell";
    auto p1 = std::make_shared<PaneSession>(1, prof, 80, 24, 1000, std::vector<Trigger>{}, "");
    auto p2 = std::make_shared<PaneSession>(2, prof, 80, 24, 1000, std::vector<Trigger>{}, "");
    auto p3 = std::make_shared<PaneSession>(3, prof, 80, 24, 1000, std::vector<Trigger>{}, "");

    auto root = std::make_unique<SplitNode>();
    root->pane = p1;

    CHECK(SplitPaneNode(root.get(), p1.get(), SplitAxis::Horizontal, p2));
    CHECK(SplitPaneNode(root.get(), p2.get(), SplitAxis::Vertical, p3));

    std::vector<PaneLayout> layouts;
    std::vector<DividerHit> divs;
    ComputePaneLayout(root.get(), nullptr, RectF{0, 0, 1000, 600}, 4.0f, layouts, divs);
    CHECK(layouts.size() == 3);
    CHECK(divs.size() == 2);

    // Directional focus: p2 is top-right, left of p2 is p1, down from p2 is p3.
    CHECK(FindDirectionalNeighbor(root.get(), p2.get(), -1, 0) == p1.get());
    CHECK(FindDirectionalNeighbor(root.get(), p2.get(), 0, 1) == p3.get());

    // Close p2, leaving p1 and p3.
    CHECK(ClosePaneNode(root, p2.get()));
    ComputePaneLayout(root.get(), nullptr, RectF{0, 0, 1000, 600}, 4.0f, layouts, divs);
    CHECK(layouts.size() == 2);
}

static void TestPowerShellVersions() {
    CHECK(PwshFolderName("7") == "PowerShell 7");
    CHECK(PwshFolderName("7-preview") == "PowerShell 7 Preview");
    CHECK(PwshFolderName("6") == "PowerShell 6");
    CHECK(StorePackageMajorVersion(
              "C:\\Program Files\\WindowsApps\\Microsoft.PowerShell_7.7.0.0_x64__8wekyb3d8bbwe\\pwsh.exe") == "7");
    CHECK(StorePackageMajorVersion(
              "C:\\Program Files\\WindowsApps\\Microsoft.PowerShellPreview_10.0.1.0_x64__8wekyb3d8bbwe\\pwsh.exe") ==
          "10");
    for (const char* odd : {"", "pwsh.exe", "\\pwsh.exe", "C:\\Apps\\PowerShell\\pwsh.exe", "C:\\x_y\\pwsh.exe",
                            "C:\\x_7\\pwsh.exe"})
        CHECK(StorePackageMajorVersion(odd).empty());

    // Every kind of install lands in the PowerShell tab.
    for (const char* cmd : {"powershell.exe -NoLogo", "\"C:\\Windows\\SysWOW64\\WindowsPowerShell\\v1.0\\powershell.exe\"",
                            "\"C:\\Program Files\\PowerShell\\7-preview\\pwsh.exe\" -NoLogo",
                            "\"C:\\Users\\me\\AppData\\Local\\Microsoft\\WindowsApps\\pwsh-preview.exe\" -NoLogo",
                            "\"C:\\Users\\me\\.dotnet\\tools\\pwsh.exe\""}) {
        Profile p;
        p.name = "x";
        p.commandLine = cmd;
        CHECK(SectionNameFor(p) == "PowerShell");
    }
}

static void TestTunnels() {
    Host web;
    web.name = "Web";
    web.host = "web.example.com";
    web.user = "me";
    web.port = 2222;
    Host sw;
    sw.name = "Switch";
    sw.protocol = HostProtocol::Telnet;
    sw.host = "10.0.0.2";
    const std::vector<Host> hosts = {web, sw};

    Tunnel t;
    t.name = "Database";
    t.host = "Web";
    t.listenPort = 15432;
    t.targetHost = "db";
    t.targetPort = 5432;
    CHECK(ValidateTunnel(t, hosts).empty());
    const std::string common =
        "ssh.exe -N -T -v -o BatchMode=yes -o ExitOnForwardFailure=yes -o ServerAliveInterval=15 "
        "-o ServerAliveCountMax=3 -o ConnectTimeout=20 -p 2222 -l me ";
    CHECK(TunnelCommandLine(t, web) == common + "-L 15432:db:5432 -- web.example.com");
    CHECK(DescribeTunnel(t) == "localhost:15432 \xE2\x86\x92 db:5432");
    Tunnel r = t;
    r.type = TunnelType::Remote;
    r.bindAddress = "*";
    r.targetHost = "::1";
    CHECK(ValidateTunnel(r, hosts).empty());
    CHECK(TunnelCommandLine(r, web) == common + "-R *:15432:[::1]:5432 -- web.example.com");
    Tunnel d = t;
    d.type = TunnelType::Dynamic;
    d.bindAddress = "127.0.0.1";
    d.targetHost = "";  // not used
    CHECK(ValidateTunnel(d, hosts).empty());
    CHECK(TunnelCommandLine(d, web) == common + "-D 127.0.0.1:15432 -- web.example.com");
    CHECK(DescribeTunnel(d) == "SOCKS proxy on 127.0.0.1:15432");

    auto bad = [&](auto change) {
        Tunnel b = t;
        change(b);
        return !ValidateTunnel(b, hosts).empty();
    };
    CHECK(bad([](Tunnel& b) { b.name = ""; }));
    CHECK(bad([](Tunnel& b) { b.host = "Switch"; }));  // telnet
    CHECK(bad([](Tunnel& b) { b.host = "Nowhere"; }));
    for (int v : {0, -1, 65536}) {
        CHECK(bad([&](Tunnel& b) { b.listenPort = v; }));
        CHECK(bad([&](Tunnel& b) { b.targetPort = v; }));
    }
    for (const char* v : {"", "-oProxyCommand=calc", "a b", "a\"b", "a;b", "a/b"}) CHECK(bad([&](Tunnel& b) { b.targetHost = v; }));
    for (const char* v : {"-x", "a b", "**"}) CHECK(bad([&](Tunnel& b) { b.bindAddress = v; }));

    Json root;
    CHECK(Json::Parse(R"({"hosts": [{"name": "Web", "host": "web"}, {"name": "Sw", "protocol": "telnet", "host": "s"}],
        "tunnels": [
        {"name": "Db", "host": "Web", "listenPort": 15432, "targetHost": "db", "targetPort": 5432, "autoStart": true},
        {"name": "Socks", "host": "Web", "type": "dynamic", "listenPort": 1080},
        {"name": "Back", "host": "Web", "type": "remote", "bindAddress": "0.0.0.0", "listenPort": 8080, "targetPort": 80},
        {"name": "Db", "host": "Web", "listenPort": 1, "targetPort": 1},
        {"name": "Telnet", "host": "Sw", "listenPort": 1, "targetPort": 1},
        {"name": "Odd", "host": "Web", "type": "sideways", "listenPort": 1, "targetPort": 1}]})", root));
    Settings s = ParseSettings(root);
    CHECK(s.tunnels.size() == 3 && s.warnings.size() == 3);
    CHECK(s.tunnels[0].autoStart && s.tunnels[0].type == TunnelType::Local && s.tunnels[0].targetPort == 5432);
    CHECK(s.tunnels[1].type == TunnelType::Dynamic && !s.tunnels[1].autoStart);
    CHECK(s.tunnels[2].type == TunnelType::Remote && s.tunnels[2].targetHost == "localhost");
    Json arr = Json::MakeArray(), again = Json::MakeObject(), hostArr = Json::MakeArray();
    for (const auto& tunnel : s.tunnels) arr.push(TunnelToJson(tunnel));
    for (const auto& host : s.hosts) hostArr.push(HostToJson(host));
    again.set("hosts", hostArr);
    again.set("tunnels", arr);
    CHECK(ParseSettings(again).tunnels == s.tunnels);

    // What ssh -v says, from OpenSSH for Windows 9.5.
    auto kind = [](const char* line) { return ClassifySshLine(line).kind; };
    CHECK(kind("OpenSSH_for_Windows_9.5p2, LibreSSL 3.8.2") == SshLogLine::Ignore);
    CHECK(kind("debug1: Connection established.") == SshLogLine::Ignore);
    CHECK(kind("Warning: Permanently added '[127.0.0.1]:22022' (ED25519) to the list of known hosts.") ==
          SshLogLine::Ignore);
    CHECK(kind("Authenticated to 127.0.0.1 ([127.0.0.1]:22022) using \"publickey\".\r") == SshLogLine::Authenticated);
    CHECK(kind("debug1: Local forwarding listening on 127.0.0.1 port 18080.") == SshLogLine::Ignore);
    CHECK(kind("debug1: channel 1: new port-listener [port listener] (inactive timeout: 0)") == SshLogLine::Forwarding);
    CHECK(kind("debug1: remote forward success for: listen 18082, connect localhost:22") == SshLogLine::Forwarding);
    CHECK(kind("bind [127.0.0.1]:135: Permission denied") == SshLogLine::Ignore);
    CHECK(kind("Could not request local forwarding.") == SshLogLine::Ignore);
    SshLogLine l = ClassifySshLine("channel_setup_fwd_listener_tcpip: cannot listen to port: 135");
    CHECK(l.kind == SshLogLine::Error && l.message.find("Port 135 can't be used") == 0);
    l = ClassifySshLine("Error: remote port forwarding failed for listen port 8080");
    CHECK(l.kind == SshLogLine::Error && l.message.find("port 8080") != std::string::npos);
    l = ClassifySshLine("nobody@127.0.0.1: Permission denied (publickey).");
    CHECK(l.kind == SshLogLine::Fatal);
    CHECK(kind("Host key verification failed.") == SshLogLine::Fatal);
    l = ClassifySshLine("ssh: connect to host 127.0.0.1 port 22022: Connection refused");
    CHECK(l.kind == SshLogLine::Error && l.message == "Connect to host 127.0.0.1 port 22022: Connection refused");
    CHECK(kind("") == SshLogLine::Ignore);

    CHECK(RetryDelayMs(1) == 2000 && RetryDelayMs(2) == 4000 && RetryDelayMs(5) == 32000);
    CHECK(RetryDelayMs(6) == 60000 && RetryDelayMs(100) == 60000);
}

static void TestHosts() {
    Host h;
    h.name = "Web server";
    h.host = "web.example.com";
    CHECK(ValidateHost(h).empty());
    CHECK(ProfileForHost(h).commandLine == "ssh.exe -p 22 -- web.example.com");
    h.user = "CORP\\me";
    h.identityFile = "C:/Users/me/my keys/id";
    h.port = 2222;
    CHECK(ValidateHost(h).empty());
    Profile p = ProfileForHost(h);
    CHECK(p.commandLine == "ssh.exe -p 2222 -l CORP\\me -i \"C:/Users/me/my keys/id\" -- web.example.com");
    CHECK(p.name == "SSH: Web server" && SectionNameFor(p) == "SSH");

    auto bad = [&](auto change) {
        Host b = h;
        change(b);
        return !ValidateHost(b).empty();
    };
    for (const char* v : {"", "-oProxyCommand=calc", "a b", "a\"b", "a;b", "a&b", "user@host", "a/b", "a\nb"})
        CHECK(bad([&](Host& b) { b.host = v; }));
    for (const char* v : {"-l", "a b", "a\"b", "%u", "a\nb"}) CHECK(bad([&](Host& b) { b.user = v; }));
    for (const char* v : {"-x", "a\"b", "C:\\keys\\", "a\nb"}) CHECK(bad([&](Host& b) { b.identityFile = v; }));
    for (int v : {0, -1, 65536}) CHECK(bad([&](Host& b) { b.port = v; }));
    CHECK(bad([&](Host& b) { b.name = ""; }));
    for (const char* v : {"10.0.0.1", "::1", "fe80::1%eth0", "my_host-1"}) CHECK(!bad([&](Host& b) { b.host = v; }));

    Json root;
    CHECK(Json::Parse(R"({"hosts": [
        {"name": "Switch", "protocol": "telnet", "host": "10.0.0.2"},
        {"name": "Web", "host": "web", "user": "me", "port": 2200},
        {"name": "Web", "host": "other"},
        {"name": "Evil", "host": "-oProxyCommand=calc"},
        {"name": "Odd", "protocol": "gopher", "host": "x"}]})", root));
    Settings s = ParseSettings(root);
    CHECK(s.hosts.size() == 2 && s.warnings.size() == 3);
    CHECK(s.hosts[0].protocol == HostProtocol::Telnet && s.hosts[0].port == 23);
    const Profile* t = s.FindProfile("Telnet: Switch");
    CHECK(t && t->type == ProfileType::Telnet && t->telnetHost == "10.0.0.2" && SectionNameFor(*t) == "Telnet");
    CHECK(s.FindProfile("SSH: Web") && s.FindProfile("SSH: Web")->commandLine == "ssh.exe -p 2200 -l me -- web");

    Json arr = Json::MakeArray(), again = Json::MakeObject();
    for (const auto& host : s.hosts) arr.push(HostToJson(host));
    again.set("hosts", arr);
    CHECK(ParseSettings(again).hosts == s.hosts);
}

static void TestSerialPresets() {
    SerialPreset p;
    p.name = "Switch console";
    p.serial.baudRate = 9600;
    CHECK(ValidateSerial(p).empty() && p.serial.port.empty());
    Profile ask = ProfileForSerial(p);
    CHECK(ask.askPort && ask.type == ProfileType::Serial && SectionNameFor(ask) == "Serial");
    CHECK(ConnectionName(ask) == "Switch console");
    ask.serial.port = "COM3";  // as chosen
    CHECK(ConnectionName(ask) == "Switch console - COM3");
    p.serial.port = "COM12";
    Profile fixed = ProfileForSerial(p);
    CHECK(!fixed.askPort && ConnectionName(fixed) == "Switch console" && fixed.serial.port == "COM12");
    CHECK(DescribeSerial(p.serial) == "9600 8N1");
    p.serial.dataBits = 7;
    p.serial.parity = "even";
    p.serial.stopBits = "1.5";
    CHECK(DescribeSerial(p.serial) == "9600 7E1.5");

    auto bad = [&](auto change) {
        SerialPreset b = p;
        change(b);
        return !ValidateSerial(b).empty();
    };
    CHECK(!bad([](SerialPreset&) {}));
    CHECK(bad([](SerialPreset& b) { b.name = ""; }) && bad([](SerialPreset& b) { b.name = "a\nb"; }));
    for (const char* v : {"COM 3", "..\\x", "C:\\file", "COM3:", "a/b"}) CHECK(bad([&](SerialPreset& b) { b.serial.port = v; }));
    for (int v : {0, -1, 30000000}) CHECK(bad([&](SerialPreset& b) { b.serial.baudRate = v; }));
    for (int v : {4, 9}) CHECK(bad([&](SerialPreset& b) { b.serial.dataBits = v; }));
    CHECK(bad([](SerialPreset& b) { b.serial.parity = "x"; }) && bad([](SerialPreset& b) { b.serial.stopBits = "3"; }));
    CHECK(bad([](SerialPreset& b) { b.serial.flowControl = ""; }) && bad([](SerialPreset& b) { b.serial.newline = "x"; }));
    CHECK(bad([](SerialPreset& b) { b.serial.charDelayMs = -1; }) && bad([](SerialPreset& b) { b.serial.lineDelayMs = 99999; }));

    Json root;
    CHECK(Json::Parse(R"({"serialPorts": [
        {"name": "Console", "baudRate": 9600, "stopBits": 2, "parity": "Odd", "localEcho": true, "newline": "crlf"},
        {"name": "Fixed", "port": "COM7"},
        {"name": "Fixed"},
        {"name": "Bad", "port": "..\\..\\file"}]})", root));
    Settings s = ParseSettings(root);
    CHECK(s.serialPorts.size() == 2 && s.warnings.size() == 2);
    const Profile* console = s.FindProfile("Serial: Console");
    CHECK(console && console->askPort && console->serial.parity == "odd" && console->serial.stopBits == "2" &&
          console->serial.newline == "crlf" && console->serial.localEcho);
    CHECK(s.FindProfile("Serial: Fixed") && s.FindProfile("Serial: Fixed")->serial.port == "COM7");
    Json arr = Json::MakeArray(), again = Json::MakeObject();
    for (const auto& preset : s.serialPorts) arr.push(SerialToJson(preset));
    again.set("serialPorts", arr);
    CHECK(ParseSettings(again).serialPorts == s.serialPorts);

    // A chosen port is saved with the workspace, and only then.
    auto leafJson = [](const Profile& profile) {
        auto tab = std::make_unique<Tab>();
        tab->root = std::make_unique<SplitNode>();
        tab->root->pane = std::make_shared<PaneSession>(1, profile, 80, 24, 100, std::vector<Trigger>{}, "");
        std::vector<std::unique_ptr<Tab>> tabs;
        tabs.push_back(std::move(tab));
        return SerializeWorkspace(tabs, 0)["tabs"].at(0)["tree"]["port"].asString();
    };
    CHECK(leafJson(ask) == "COM3" && leafJson(fixed).empty());
}

static void TestTelnetCodec() {
    auto bytes = [](std::initializer_list<int> v) {
        std::string s;
        for (int b : v) s += static_cast<char>(b);
        return s;
    };
    TelnetCodec c(80, 24);
    std::string reply;
    auto in = [&](const std::string& s) {
        reply.clear();
        return c.Receive(s.data(), s.size(), reply);
    };
    CHECK(in("plain") == "plain" && reply.empty());
    CHECK(in("a" + bytes({255, 255}) + "b") == "a" + bytes({255}) + "b");  // an escaped 255
    CHECK(in(std::string("x\r\0y\r\nz", 7)) == "x\ry\r\nz");

    CHECK(!c.remoteEcho());
    CHECK(in(bytes({255, 251, 1})).empty() && reply == bytes({255, 253, 1}) && c.remoteEcho());
    in(bytes({255, 251, 1}));
    CHECK(reply.empty());  // no answer to what is already so, or both sides would loop
    in(bytes({255, 252, 1}));
    CHECK(reply == bytes({255, 254, 1}) && !c.remoteEcho());
    in(bytes({255, 251, 99, 255, 253, 99}));
    CHECK(reply == bytes({255, 254, 99, 255, 252, 99}));  // unknown options are refused

    CHECK(c.Resize(100, 30).empty());  // not asked for yet
    in(bytes({255, 253, 31}));
    CHECK(reply == bytes({255, 251, 31, 255, 250, 31, 0, 100, 0, 30, 255, 240}));
    CHECK(c.Resize(255, 300) == bytes({255, 250, 31, 0, 255, 255, 1, 44, 255, 240}));

    in(bytes({255, 250, 24, 1, 255, 240}));
    CHECK(reply.empty());  // terminal type not agreed
    in(bytes({255, 253, 24}));
    CHECK(reply == bytes({255, 251, 24}));
    in(bytes({255, 250, 24, 1, 255, 240}));
    CHECK(reply == bytes({255, 250, 24, 0}) + "xterm-256color" + bytes({255, 240}));

    // Commands split across reads, and an endless subnegotiation.
    CHECK(in("a" + bytes({255})) == "a" && in(bytes({253})).empty() && in(bytes({3}) + "b") == "b");
    CHECK(reply == bytes({255, 251, 3}));
    CHECK(in(bytes({255, 250, 24}) + std::string(100000, 'x')).empty());
    CHECK(in(bytes({255, 240}) + "ok") == "ok");

    CHECK(c.Encode("ls\r") == "ls\r\n" && c.Encode("a\r\nb") == "a\r\nb");
    CHECK(c.Encode(bytes({255})) == bytes({255, 255}));
}

#ifdef _WIN32
// A real connection to a server on this machine.
static void TestTelnetSession() {
    WSADATA wsa{};
    CHECK(WSAStartup(MAKEWORD(2, 2), &wsa) == 0);
    SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int size = sizeof(address);
    CHECK(bind(listener, reinterpret_cast<sockaddr*>(&address), size) == 0 && listen(listener, 2) == 0);
    getsockname(listener, reinterpret_cast<sockaddr*>(&address), &size);

    Profile prof;
    prof.name = "Telnet: test";
    prof.type = ProfileType::Telnet;
    prof.telnetHost = "127.0.0.1";
    prof.telnetPort = ntohs(address.sin_port);

    auto waitFor = [](auto done) {
        for (int i = 0; i < 500 && !done(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        return done();
    };
    {
        PaneSession pane(1, prof, 90, 25, 1000, {}, "");
        CHECK(pane.Start(nullptr));
        SOCKET peer = accept(listener, nullptr, nullptr);
        DWORD timeout = 5000;
        setsockopt(peer, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
        std::string got;
        auto receive = [&](const std::string& until) {
            char buf[1024];
            while (got.find(until) == std::string::npos) {
                int n = recv(peer, buf, sizeof(buf), 0);
                if (n <= 0) return false;
                got.append(buf, static_cast<size_t>(n));
            }
            return true;
        };
        auto shows = [&](const std::u32string& text) {
            return waitFor([&] {
                pane.DrainOutput(true);
                return pane.terminal().GetAllText().find(text) != std::u32string::npos;
            });
        };
        const char hello[] = "\xFF\xFB\x01\xFF\xFD\x1Flogin: ";
        send(peer, hello, sizeof(hello) - 1, 0);
        CHECK(shows(U"login:"));
        CHECK(receive(std::string("\xFF\xFA\x1F\x00\x5A\x00\x19\xFF\xF0", 9)));  // 90 x 25
        pane.SendInput("me\r");
        CHECK(receive("me\r\n"));
        CHECK(pane.terminal().GetAllText().find(U"me") == std::u32string::npos);  // the server does the echoing
        pane.Resize(70, 20);
        CHECK(receive(std::string("\xFF\xFA\x1F\x00\x46\x00\x14\xFF\xF0", 9)));
        const std::string big(300000, 'x');
        pane.SendInput(big + "END\r");
        CHECK(receive("END\r\n"));
        send(peer, "\r\nbye", 5, 0);
        closesocket(peer);
        CHECK(waitFor([&] { return pane.hasExited(); }));
        CHECK(shows(U"bye") && shows(U"Connection closed"));
        CHECK(shows(U"bye\r\n[Connection closed"));  // on its own line
        pane.SendInput("ignored");
        pane.Resize(80, 24);
    }
    {  // Closing the session closes the connection.
        PaneSession pane(1, prof, 80, 24, 1000, {}, "");
        CHECK(pane.Start(nullptr));
        SOCKET peer = accept(listener, nullptr, nullptr);
        DWORD timeout = 5000;
        setsockopt(peer, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
        pane.Terminate();
        char c;
        CHECK(recv(peer, &c, 1, 0) <= 0 && WSAGetLastError() != WSAETIMEDOUT);
        closesocket(peer);
    }
    closesocket(listener);
    {  // Nothing is listening any more.
        PaneSession pane(1, prof, 80, 24, 1000, {}, "");
        CHECK(pane.Start(nullptr));
        CHECK(waitFor([&] { return pane.hasExited(); }) && pane.exitCode() == 1);
        pane.DrainOutput(true);
        CHECK(pane.terminal().GetAllText().find(U"Could not connect") != std::u32string::npos);
    }
    for (int i = 0; i < 20; ++i) {  // Closing at once, while it is still connecting.
        PaneSession pane(1, prof, 80, 24, 1000, {}, "");
        CHECK(pane.Start(nullptr));
        pane.Terminate();
    }
    WSACleanup();
}
#endif

#ifdef _WIN32
static bool WaitForExit(PaneSession& p, int timeoutMs) {
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (!p.hasExited() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return p.hasExited();
}

static Profile CmdProfile(const std::string& commandLine) {
    Profile prof;
    prof.name = "TestCmd";
    prof.commandLine = commandLine;
    return prof;
}

// The shell exiting on its own must be noticed, with its exit code and all of its output.
static void TestConPtyNaturalExit() {
    for (int i = 0; i < 10; ++i) {
        PaneSession p(1, CmdProfile("cmd.exe /d /c \"echo first& echo last-line& exit 7\""), 80, 24, 1000, {}, "");
        CHECK(p.Start(nullptr));
        CHECK(WaitForExit(p, 5000));
        CHECK(p.exitCode() == 7);
        CHECK(!p.isAlive());
        p.DrainOutput(true);
        std::u32string text = p.terminal().GetAllText();
        CHECK(text.find(U"first") != std::u32string::npos);
        CHECK(text.find(U"last-line") != std::u32string::npos);
        p.Resize(100, 30);  // Must be harmless once the pseudoconsole has gone.
        p.SendInput("x");
    }
}

// Typing "exit" into an interactive shell is the case users hit.
static void TestConPtyInteractiveExit() {
    PaneSession p(1, CmdProfile("cmd.exe /d"), 80, 24, 1000, {}, "");
    CHECK(p.Start(nullptr));
    p.SendCommandLine("exit 9");
    CHECK(WaitForExit(p, 5000));
    CHECK(p.exitCode() == 9);
}

// Closing a pane must not hang, whether its shell is idle, busy, just started or already exiting.
static void TestConPtyTerminate() {
    auto timed = [](const char* cmd, int delayMs) {
        PaneSession p(1, CmdProfile(cmd), 80, 24, 1000, {}, "");
        CHECK(p.Start(nullptr));
        std::this_thread::sleep_for(std::chrono::milliseconds(delayMs));
        auto t0 = std::chrono::steady_clock::now();
        p.Terminate();
        CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(3));
        p.Terminate();  // Idempotent.
    };
    timed("cmd.exe /d", 500);
    timed("cmd.exe /d /c \"for /l %i in (1,1,1000000) do @echo flood %i\"", 500);
    for (int delay = 0; delay <= 100; delay += 10) {
        timed("cmd.exe /d", delay);
        timed("cmd.exe /d /c exit 3", delay);
    }
}
#endif

int main() {
    TestBasicPrint();
    TestWrapAndScroll();
    TestCursorAndErase();
    TestSgr();
    TestAltScreen();
    TestPrivateSequences();
    TestSgrSubParameters();
    TestPacedWriter();
    TestOscAndMarks();
    TestDsr();
    TestWideAndSearch();
    TestScrollRegion();
    TestResize();
    TestJson();
    TestParseColor();
    TestConfigInheritanceAndConflicts();
    TestHotkeySettings();
    TestSections();
    TestSectionOrderAndSettingsEdits();
    TestHiddenSections();
    TestShortcutSettings();
    TestWslTitles();
    TestTabNumbers();
    TestHosts();
    TestTunnels();
    TestPowerShellVersions();
    TestSerialPresets();
    TestTelnetCodec();
    TestWorkspaceSplitsAndNavigation();
#ifdef _WIN32
    TestTelnetSession();
    TestConPtyNaturalExit();
    TestConPtyInteractiveExit();
    TestConPtyTerminate();
#endif
    if (g_failures == 0) std::printf("All tests passed\n");
    return g_failures == 0 ? 0 : 1;
}
