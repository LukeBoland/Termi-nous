// Portable unit tests for Terminal, Json, Config, PaneSession, and Workspace.
// Build on any platform:  cmake -B build -DTERMINOUS_TESTS_ONLY=ON && cmake --build build && ctest --test-dir build
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>

#include "../src/Config.h"
#include "../src/Json.h"
#include "../src/Session.h"
#include "../src/Terminal.h"
#include "../src/Utf.h"
#include "../src/Workspace.h"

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
    CHECK(none.size() == 6);
    CHECK(none[0].name == "PowerShell" && none[1].name == "Command Prompt" && none[5].name == "Serial");

    std::vector<Profile> profiles = {make("Python", "python.exe"), make("Windows PowerShell", "powershell.exe"),
                                     make("Command Prompt", "cmd.exe"), make("PowerShell 7", "pwsh.exe"),
                                     make("Hidden", "hidden.exe")};
    profiles[4].hidden = true;
    tabs.push_back(std::make_unique<Tab>());
    tabs.back()->section = "Removed";
    auto s = BuildSections(profiles, tabs);
    CHECK(s.size() == 8);
    CHECK((s[0].profiles == std::vector<size_t>{1, 3}));
    CHECK((s[1].profiles == std::vector<size_t>{2}));
    CHECK(s[6].name == "Python" && s[7].name == "Removed");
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
    tabs.clear();
    NumberTabs(tabs);
}

static void TestSectionOrderAndSettingsEdits() {
    std::vector<std::unique_ptr<Tab>> tabs;
    auto s = BuildSections({}, tabs, {"Serial", "Unknown", "Command Prompt"});
    CHECK(s.size() == 6);
    CHECK(s[0].name == "Serial" && s[1].name == "Command Prompt" && s[2].name == "PowerShell" && s[5].name == "SSH");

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
    TestWslTitles();
    TestTabNumbers();
    TestWorkspaceSplitsAndNavigation();
#ifdef _WIN32
    TestConPtyNaturalExit();
    TestConPtyInteractiveExit();
    TestConPtyTerminate();
#endif
    if (g_failures == 0) std::printf("All tests passed\n");
    return g_failures == 0 ? 0 : 1;
}
