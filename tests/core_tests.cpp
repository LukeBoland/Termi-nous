// Portable unit tests for Terminal, Json, Config, PaneSession, and Workspace.
// Build on any platform:  cmake -B build -DTERMINOUS_TESTS_ONLY=ON && cmake --build build && ctest --test-dir build
#include <atomic>
#include <random>
#include <sstream>
#include <stdexcept>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <map>
#include <memory>
#include <cmath>
#include <limits>
#include <regex>
#include <string>
#include <thread>

#include "ErrorLog.h"
#include "FileNames.h"
#include "../src/Config.h"
#include "../src/MoreSettings.h"
#ifdef _WIN32
#include "../src/AgentBox.h"
#include "../src/DialogKit.h"
#endif
#include "../src/Json.h"
#include "../src/Session.h"
#include "../src/SmartLinks.h"
#include "../plugins/ssh/Sftp.h"
#include "../plugins/ssh/SftpDrag.h"
#include "../plugins/serial/SerialConfig.h"
#include "../plugins/tftp/Tftp.h"
#include "../plugins/telnet/Telnet.h"
#include "../plugins/telnet/TelnetHosts.h"
#include "../src/Accessibility.h"
#include "../src/AgentAccess.h"
#include "../src/AgentPipe.h"
#include "../src/AuditLog.h"
#include "../src/ConnectionBook.h"
#include "../src/HostLookup.h"
#include "../src/IconPack.h"
#include "../src/SecretVault.h"
#include "../src/SettingsRepository.h"
#include "../src/Terminal.h"
#include "../src/KittyKeys.h"
#include "../src/HelpWindow.h"
#include "../src/Images.h"
#include "../src/SyncGate.h"
#include "../plugins/ssh/SshConfig.h"
#include "../plugins/ssh/SshKeys.h"
#include "../plugins/ssh/Tunnels.h"
#include "../plugins/agents/Agents.h"
#include "../plugins/containers/Containers.h"
#include "../plugins/cloud/CloudDiscovery.h"
#include "../plugins/everything/EverythingIpc.h"
#include "../src/FileSearch.h"
#include "../src/ShellPaths.h"
#include "../src/AiServers.h"
#include "../src/Timezone.h"
#include "../plugins/vault/VaultParse.h"
#include "../plugins/ftp/FtpCore.h"
#include "../plugins/dosbox/DosBox.h"
#include "../plugins/inspector/Highlight.h"
#include "../plugins/inspector/Markdown.h"
#include "../plugins/inspector/Rtf.h"
#include "../plugins/inspector/Structured.h"
#include "../plugins/transfer/FileTransfer.h"
#include "../plugins/rdp/RdpHosts.h"
#include "../plugins/vnc/Rfb.h"
#include "../plugins/vnc/VncHosts.h"
#include "../plugins/assistant/AiCore.h"
#include "../plugins/assistant/Markdown.h"
#include "../plugins/rcon/RconCore.h"
#include "../plugins/webconsoles/WcCore.h"
#include "../plugins/python/Pythons.h"
#include "../plugins/scanner/Scan.h"
#include "../plugins/netmap/Controllers.h"
#include "../plugins/netmap/Map.h"
#include "../plugins/netmap/Snmp.h"
#include "../plugins/ssh/PrSync.h"
#include "../src/BannerLayout.h"
#include "../src/Autostart.h"
#include "../src/Folds.h"
#include "../src/SearchAll.h"
#include "../src/PaneDiff.h"
#include "../src/Theme.h"
#include "../src/Secrets.h"
#include "../src/ShellIntegration.h"
#include "../src/WtImport.h"
#ifdef _WIN32
#include "../plugins/assistant/AiHttp.h"
#endif
#include "../src/Utf.h"
#include "../src/Paste.h"
#include "../src/Updater.h"
#include "../src/Workspace.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <wincred.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <crtdbg.h>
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

// OSC 8 hyperlinks and plain http(s):// addresses are recognised for Ctrl+Click (SmartLinks.h).
static void TestSmartLinks() {
    // IsWebTarget: the schemes a Ctrl+Click opens in the browser (or the mail/FTP program).
    CHECK(IsWebTarget("http://example.com"));
    CHECK(IsWebTarget("https://example.com/path"));
    CHECK(IsWebTarget("mailto:a@b.c"));
    CHECK(IsWebTarget("ftp://example.com/file"));
    CHECK(IsWebTarget("HTTP://example.com"));   // the scheme is matched in any case
    CHECK(!IsWebTarget("file:///C:/x"));
    CHECK(!IsWebTarget("ssh://host"));
    CHECK(!IsWebTarget("x-custom:value"));
    CHECK(!IsWebTarget(""));

    // An OSC 8 hyperlink: every cell of the link leads to its target, and only those cells.
    {
        Terminal t(20, 2);
        t.Feed("\x1b]8;;https://example.com\x07link\x1b]8;;\x07 rest");
        const Line& l = t.GetLine(t.screenTop());
        CHECK(l.cells[0].link != 0 && l.cells[3].link == l.cells[0].link);
        CHECK(l.cells[4].link == 0 && l.cells[5].link == 0);  // the space and what follows are outside the link
        CHECK(LinkTargetAt(t, t.screenTop(), 0) == "https://example.com");
        CHECK(LinkTargetAt(t, t.screenTop(), 3) == "https://example.com");
        CHECK(LinkTargetAt(t, t.screenTop(), 4).empty());
        CHECK(LinkTargetAt(t, t.screenTop(), 5).empty());
    }

    // A plain http(s):// address, wherever it sits on the line, and not just any token.
    {
        Terminal t(60, 2);
        t.Feed("see http://example.com/x and https://foo.org");
        // "see " = 4 columns, "http://example.com/x" = 20, " and " = 5, "https://foo.org" = 14.
        CHECK(LinkTargetAt(t, t.screenTop(), 4) == "http://example.com/x");
        CHECK(LinkTargetAt(t, t.screenTop(), 23) == "http://example.com/x");
        CHECK(LinkTargetAt(t, t.screenTop(), 29) == "https://foo.org");
        CHECK(LinkTargetAt(t, t.screenTop(), 42) == "https://foo.org");
        CHECK(LinkTargetAt(t, t.screenTop(), 0).empty());   // "see" is not a link
        CHECK(LinkTargetAt(t, t.screenTop(), 25).empty());  // "and" is not a link
        CHECK(LinkTargetAt(t, t.screenTop(), 999).empty()); // past the end
        CHECK(LinkTargetAt(t, t.screenTop(), -1).empty());
    }

    // A web address wrapped in punctuation: the brackets are not part of the link.
    {
        Terminal t(30, 2);
        t.Feed("(https://example.org/x)");
        CHECK(LinkTargetAt(t, t.screenTop(), 1) == "https://example.org/x");
        CHECK(LinkTargetAt(t, t.screenTop(), 0).empty());  // the "("
    }
}

// Trigger highlights are found in a line's UTF-8 and drawn in cells: each byte maps to the cells of its character.
static void TestLineUtf8Cells() {
    Terminal t(30, 2);
    t.Feed("\xE2\x94\x82  Fatal \xE7\x95\x8C error   ");  // "│  Fatal 界 error", then spaces
    std::vector<int> cellOf, cellEndOf;
    const std::string line = t.LineUtf8(t.screenTop(), cellOf, cellEndOf);
    CHECK(line == "\xE2\x94\x82  Fatal \xE7\x95\x8C error");  // trailing spaces trimmed
    CHECK(cellOf.size() == line.size() && cellEndOf.size() == line.size());
    const size_t fatal = line.find("Fatal"), error = line.find("error"), wide = line.find("\xE7\x95\x8C");
    CHECK(cellOf[fatal] == 3 && cellEndOf[fatal + 4] == 8);  // after │ (3 bytes, 1 cell) and two spaces
    CHECK(cellOf[wide] == 9 && cellOf[wide + 2] == 9 && cellEndOf[wide + 2] == 11);  // 界 takes two cells
    CHECK(cellOf[error] == 12 && cellEndOf[error + 4] == 17);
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
    CHECK(t.promptCount() == 1 && t.lastExitCode() == -1);  // the code counts once the next prompt comes
    t.Feed("\x1b]133;A\x07$ \x1b]133;B\x07");
    CHECK(t.promptCount() == 2 && t.lastExitCode() == 2 && t.commandMarks().back().commandColumn == 2);
    t.Feed("x\r\n\x1b]133;D\x07\x1b]133;A\x07");  // finished without a code: not the one before
    CHECK(t.promptCount() == 3 && t.lastExitCode() == -1);
    t.Feed("\x1b]9;9;\"C:\\Users\\me\"\x1b\\");
    CHECK(t.workingDirectory() == "C:\\Users\\me");
}

// Command blocks: how long a command took (from Enter, or C) and the command typed, for running it again.
static void TestCommandBlocks() {
    uint64_t now = 1000;
    Terminal t(20, 6);
    t.clock = [&] { return now; };
    // PowerShell's and Command Prompt's marks have no C: the start is Enter, noted by the pane.
    t.Feed("\x1b]133;A\x07$ \x1b]133;B\x07" "echo hi");
    t.NoteCommandStarted();
    now = 1500;
    t.NoteCommandStarted();  // a second Enter, as typed ahead, doesn't move it
    t.Feed("\r\nhi\r\n");
    now = 4200;
    t.Feed("\x1b]133;D;0\x07\x1b]133;A\x07$ \x1b]133;B\x07");
    const CommandMark first = t.commandMarks()[0];
    CHECK(first.startedMs == 1000 && first.finishedMs == 4200);
    CHECK(DurationText(first) == "3.2 s" && OutcomeText(first) == "exit 0, 3.2 s");
    CHECK(t.CommandText(first) == U"echo hi");
    // The prompt now waiting: no command, no outcome.
    CHECK(t.CommandText(t.commandMarks().back()).empty() && OutcomeText(t.commandMarks().back()).empty());

    // A shell that marks C: the start is there. A command longer than the width, over the lines it wrapped onto.
    t.Feed("abcdefghijklmnopqrstuvwxyz");
    now = 10000;
    t.Feed("\r\n\x1b]133;C\x07out\r\n");
    now = 52000;
    t.Feed("\x1b]133;D;1\x07\x1b]133;A\x07$ \x1b]133;B\x07");
    const CommandMark second = t.commandMarks()[1];
    CHECK(second.startedMs == 10000 && OutcomeText(second) == "exit 1, 42 s");
    CHECK(t.CommandText(second) == U"abcdefghijklmnopqrstuvwxyz");

    // Formats, and what isn't known.
    CommandMark m;
    m.endLine = 5;
    m.startedMs = 1;
    m.finishedMs = 1 + 185000;
    CHECK(DurationText(m) == "3 min 05 s");
    m.finishedMs = 1 + 3720000;
    CHECK(DurationText(m) == "1 h 02 min");
    m.startedMs = 0;
    m.exitCode = 1;
    CHECK(DurationText(m).empty() && OutcomeText(m) == "exit 1");
    m.endLine = -1;  // still running
    CHECK(OutcomeText(m).empty());
    KeyChord k;
    CHECK(ParseKeyChord("ctrl+shift+.", k) && k.vk == 0xBE);  // rerunCommand's default
}

// Finding text in every session: one hit per line, the latest first, terminals in order, previews around the match.
static void TestSearchAll() {
    Terminal a(40, 4), b(40, 4);
    a.Feed("error one\r\nfine\r\nan Error and an error\r\n");
    b.Feed("nothing here\r\nlast error\r\n");
    const auto hits = SearchTerminals({&a, &b}, U"ERROR");
    CHECK(hits.size() == 3);
    CHECK(hits[0].terminal == 0 && hits[0].preview == "an Error and an error" && hits[0].count == 2 &&
          hits[0].match.col == 3);
    CHECK(hits[1].terminal == 0 && hits[1].preview == "error one" && hits[1].count == 1);
    CHECK(hits[2].terminal == 1 && hits[2].preview == "last error");
    CHECK(SearchTerminals({&a, &b}, U"ERROR", 2).size() == 2);
    CHECK(SearchTerminals({&a, &b}, U"").empty() && SearchTerminals({&a, nullptr}, U"fine").size() == 1);

    // A long line: cut around the match, with "..." where it goes on.
    Terminal wide(200, 2);
    std::string text(60, 'a');
    text += "NEEDLE";
    text += std::string(80, 'b');
    wide.Feed(text);
    const auto cut = SearchTerminals({&wide}, U"needle");
    CHECK(cut.size() == 1);
    const std::string& p = cut[0].preview;
    CHECK(p.rfind("...", 0) == 0 && p.size() >= 3 && p.substr(p.size() - 3) == "..." &&
          p.find("NEEDLE") != std::string::npos && p.find("NEEDLE") < p.size() / 2);
    CHECK(MatchPreview(wide, cut[0].match, 1000) == text);
}

static size_t CountOf(const std::string& s, const std::string& what) {
    size_t n = 0;
    for (size_t at = s.find(what); at != std::string::npos; at = s.find(what, at + 1)) ++n;
    return n;
}

// Comparing panes: lines as written (wrapped rows joined), the shortest diff, and the text shown.
static void TestPaneDiff() {
    Terminal t(10, 4);
    t.Feed("short\r\n0123456789abcdef\r\nend\r\n\r\n");
    const auto lines = LogicalLines(t);
    CHECK(lines.size() == 3 && lines[1] == U"0123456789abcdef" && lines[2] == U"end");

    auto L = [](std::initializer_list<const char32_t*> xs) {
        std::vector<std::u32string> v;
        for (auto x : xs) v.push_back(x);
        return v;
    };
    auto ops = [](const std::vector<DiffLine>& d) {
        std::string s;
        for (const auto& l : d) s += l.op == ' ' ? '=' : l.op;
        return s;
    };
    CHECK(ops(DiffLines(L({U"a", U"b", U"c"}), L({U"a", U"b", U"c"}))) == "===");
    CHECK(ops(DiffLines(L({U"a", U"b", U"c"}), L({U"a", U"x", U"c"}))) == "=-+=");
    CHECK(ops(DiffLines(L({U"a", U"b", U"c", U"d"}), L({U"a", U"c", U"d", U"e"}))) == "=-==+");
    CHECK(ops(DiffLines({}, L({U"a", U"b"}))) == "++" && ops(DiffLines(L({U"a"}), {})) == "-" &&
          DiffLines({}, {}).empty());
    // The classic: ABCABBA to CBABAC takes five edits.
    const auto abc = DiffLines(L({U"A", U"B", U"C", U"A", U"B", U"B", U"A"}),
                               L({U"C", U"B", U"A", U"B", U"A", U"C"}));
    const DiffCounts c = CountDiff(abc);
    CHECK(c.removed + c.added == 5 && c.same == 4);
    // Each side's lines, in order, come back from the diff; line numbers follow.
    std::vector<std::u32string> backA, backB;
    for (const auto& l : abc) {
        if (l.op != '+') { CHECK(l.a == backA.size()); backA.push_back(l.text); }
        if (l.op != '-') { CHECK(l.b == backB.size()); backB.push_back(l.text); }
    }
    CHECK(backA.size() == 7 && backA[2] == U"C" && backB.size() == 6 && backB[5] == U"C");
    // Bigger, and past the limit: all of the middle taken as changed, the same start and end kept.
    std::vector<std::u32string> big1, big2;
    for (int i = 0; i < 3000; ++i) {
        big1.push_back(U"line " + DecodeUtf8(std::to_string(i)));
        big2.push_back(i % 100 == 7 ? U"changed" : big1.back());
    }
    const DiffCounts bc = CountDiff(DiffLines(big1, big2));
    CHECK(bc.removed == 30 && bc.added == 30 && bc.same == 2970);
    const DiffCounts capped = CountDiff(DiffLines(big1, big2, 10));
    CHECK(capped.same == 7 + 92 && capped.removed == 3000 - 99 && capped.added == 3000 - 99);

    // The text: names, counts, a hunk with three lines of context either side, colours.
    std::vector<std::u32string> x, y;
    for (int i = 1; i <= 20; ++i) x.push_back(DecodeUtf8(std::to_string(i)));
    y = x;
    y[9] = U"ten";
    const std::string text = RenderDiff(DiffLines(x, y), "left", "right");
    CHECK(text.find("--- left (20 lines)") != std::string::npos && text.find("+++ right (20 lines)") != std::string::npos);
    CHECK(text.find("1 line only in the first, 1 line only in the second, 19 in both.") != std::string::npos);
    CHECK(text.find("@@ -7,7 +7,7 @@") != std::string::npos);
    CHECK(text.find("\x1b[31m- 10\x1b[0m") != std::string::npos && text.find("\x1b[32m+ ten\x1b[0m") != std::string::npos);
    CHECK(text.find("  6") == std::string::npos && text.find("  7\x1b") != std::string::npos &&
          text.find("  13\x1b") != std::string::npos && text.find("  14") == std::string::npos);
    // Two changes close together share a hunk; far apart, two.
    y[12] = U"thirteen";
    CHECK(CountOf(RenderDiff(DiffLines(x, y), "a", "b"), "@@ -") == 1);
    y[12] = U"13";
    y[1] = U"two";
    y[18] = U"nineteen";
    CHECK(CountOf(RenderDiff(DiffLines(x, y), "a", "b"), "@@ -") == 3);
    CHECK(RenderDiff(DiffLines(x, x), "a", "b").find("They are the same.") != std::string::npos);
    // What a pane shows of it, through the terminal: lines as written.
    Terminal shown(60, 10);
    shown.Feed(RenderDiff(DiffLines(x, y), "a", "b"));
    CHECK(LogicalLines(shown).front() == U"Comparing two panes");
}

// Looks: the background picture's settings and where it goes, and colour schemes to and from files.
static void TestTheme() {
    Json root;
    const bool parsed = Json::Parse(R"({
        "backgroundImage": "%USERPROFILE%\\Pictures\\sea.jpg",
        "backgroundImageOpacity": 1.7,
        "profiles": [
            {"name": "Plain", "commandline": "cmd.exe"},
            {"name": "Off", "commandline": "cmd.exe", "backgroundImage": "none"},
            {"name": "Own", "commandline": "cmd.exe", "backgroundImage": "C:\\a.png",
             "backgroundImageOpacity": 0.5, "backgroundImageStretch": "uniform"}
        ]
    })", root);
    CHECK(parsed);
    const Settings s = ParseSettings(root);
    CHECK(s.backgroundImageOpacity == 1.0 && s.backgroundImageStretch == "fill");  // kept within 0..1
    const BackgroundImage plain = BackgroundFor(s, *s.FindProfile("Plain"));
    CHECK(plain.path == "%USERPROFILE%\\Pictures\\sea.jpg" && plain.opacity == 1.0 && plain.stretch == "fill");
    CHECK(BackgroundFor(s, *s.FindProfile("Off")).path.empty());
    const BackgroundImage own = BackgroundFor(s, *s.FindProfile("Own"));
    CHECK(own.path == "C:\\a.png" && own.opacity == 0.5 && own.stretch == "uniform");
    CHECK(BackgroundFor(Settings(), Profile()).path.empty() && Settings().backgroundImageOpacity == 0.3);

    // A 200x100 picture in a 100x100 area.
    const RectF area{0, 0, 100, 100};
    auto same = [](const RectF& r, float l, float t, float rr, float b) {
        return std::abs(r.left - l) < 0.01f && std::abs(r.top - t) < 0.01f && std::abs(r.right - rr) < 0.01f &&
               std::abs(r.bottom - b) < 0.01f;
    };
    CHECK(same(BackgroundImageRect(area, 200, 100, "fill"), -50, 0, 150, 100));      // covers, cut at the sides
    CHECK(same(BackgroundImageRect(area, 200, 100, "uniform"), 0, 25, 100, 75));     // all of it, bars above and below
    CHECK(same(BackgroundImageRect(area, 200, 100, "stretch"), 0, 0, 100, 100));
    CHECK(same(BackgroundImageRect(area, 200, 100, "none"), -50, 0, 150, 100));      // as it is, centred
    CHECK(same(BackgroundImageRect(area, 40, 20, "none"), 30, 40, 70, 60));
    CHECK(same(BackgroundImageRect(RectF{10, 20, 110, 70}, 50, 50, "fill"), 10, -5, 110, 95));
    CHECK(same(BackgroundImageRect(area, 0, 0, "fill"), 0, 0, 100, 100));

    // Exported as settings.json and Windows Terminal have them, and read back the same.
    const ColorScheme campbell = BuiltinSchemes()[0];
    const Json exported = SchemeToJson(campbell);
    CHECK(exported["name"].asString() == campbell.name && exported["brightWhite"].asString().size() == 7 &&
          exported["background"].asString()[0] == '#' && exported["cursorColor"].isString());
    std::string error;
    const auto back = ParseSchemeFile(exported.Dump(2), "file", &error);
    CHECK(back.size() == 1 && back[0].Dump(0) == exported.Dump(0));
    Json withScheme;
    Json schemes = Json::MakeArray();
    schemes.push(exported);
    withScheme.set("schemes", schemes);
    Json theirs;
    CHECK(Json::Parse(withScheme.Dump(2), theirs));
    // A scheme by a built-in's name takes its place: found by name.
    Profile usingIt;
    usingIt.colorScheme = campbell.name;
    const Settings withIt = ParseSettings(theirs);
    const ColorScheme roundTrip = withIt.SchemeFor(usingIt);
    bool samePalette = roundTrip.name == campbell.name && roundTrip.background == campbell.background &&
                       roundTrip.cursor == campbell.cursor && roundTrip.selection == campbell.selection;
    for (int i = 0; i < 16; ++i) samePalette = samePalette && roundTrip.palette[i] == campbell.palette[i];
    CHECK(samePalette);

    // Lists, settings files with "schemes" (profiles there aren't schemes), comments, nothing usable.
    CHECK(ParseSchemeFile(R"([{"name": "A", "red": "#FF0000"}, {"name": "B"}, 3])", "f").size() == 2);
    const auto fromSettings = ParseSchemeFile(R"({
        // a settings file
        "profiles": {"list": []},
        "schemes": [{"name": "Night", "background": "#000010", "unknownKey": 1}],
    })", "f");
    CHECK(fromSettings.size() == 1 && fromSettings[0]["name"].asString() == "Night" &&
          fromSettings[0]["unknownKey"].isNull());
    CHECK(ParseSchemeFile(R"({"background": "#123456"})", "Unnamed File")[0]["name"].asString() == "Unnamed File");
    CHECK(ParseSchemeFile(R"({"profiles": []})", "f", &error).empty() && !error.empty());
    CHECK(ParseSchemeFile("not json", "f", &error).empty() && !error.empty());

    // iTerm2's .itermcolors: named after the file; components 0..1 to #RRGGBB; other keys left alone.
    const std::string iterm = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\">\n<dict>\n\t<key>Ansi 0 Color</key>\n\t<dict>\n\t\t<key>Blue Component</key>\n\t\t<real>0.0</real>\n\t\t<key>Color Space</key>\n\t\t<string>sRGB</string>\n\t\t<key>Green Component</key>\n\t\t<real>0.0</real>\n\t\t<key>Red Component</key>\n\t\t<real>0.0</real>\n\t</dict>\n\t<key>Ansi 9 Color</key>\n\t<dict>\n\t\t<key>Red Component</key><real>1</real><key>Green Component</key><real>0.5</real><key>Blue Component</key><real>0.25</real>\n\t</dict>\n\t<key>Background Color</key>\n\t<dict>\n\t\t<key>Red Component</key><real>0.0039215688</real><key>Green Component</key><real>0.0862745</real><key>Blue Component</key><real>0.15294118</real>\n\t</dict>\n\t<key>Selection Color</key>\n\t<dict>\n\t\t<key>Red Component</key><real>0.2</real><key>Green Component</key><real>0.2</real><key>Blue Component</key><real>0.2</real>\n\t</dict>\n\t<key>Some Other Key</key>\n\t<string>x</string>\n</dict>\n</plist>\n";
    const auto it = ParseSchemeFile(iterm, "Deep Sea", &error);
    CHECK(it.size() == 1);
    if (!it.empty()) {
        CHECK(it[0]["name"].asString() == "Deep Sea" && it[0]["black"].asString() == "#000000" &&
              it[0]["brightRed"].asString() == "#FF8040" && it[0]["background"].asString() == "#011627" &&
              it[0]["selectionBackground"].asString() == "#333333" && it[0]["foreground"].isNull());
        Json holder = Json::MakeObject();
        Json list = Json::MakeArray();
        list.push(it[0]);
        holder.set("schemes", list);
        CHECK(ParseSettings(holder).schemes.back().palette[9] == 0xFF8040);
    }
    CHECK(ParseSchemeFile("<plist><dict></dict></plist>", "x", &error).empty() && !error.empty());

    // UI chrome palettes (dark, light, highContrast) & WCAG 2.1 contrast ratios.
    CHECK(std::abs(ContrastRatio(0xFFFFFF, 0x000000) - 21.0) < 0.01);
    CHECK(std::abs(ContrastRatio(0x3B82F6, 0x3B82F6) - 1.0) < 0.001);
    CHECK(std::abs(ContrastRatio(0x111827, 0xFFFFFF) - ContrastRatio(0xFFFFFF, 0x111827)) < 0.001);

    const UiPalette dark = UiPaletteFor("dark");
    const UiPalette light = UiPaletteFor("light");
    const UiPalette hc = UiPaletteFor("highContrast");
    CHECK(!dark.isLight && !dark.isHighContrast);
    CHECK(light.isLight && !light.isHighContrast);
    CHECK(!hc.isLight && hc.isHighContrast);

    // Light theme styles all surfaces light (not just the tab bar).
    CHECK(light.barBg == 0xDFE3E8 && light.overlayBg == 0xFFFFFF && light.menuBg == 0xFFFFFF &&
          light.paneHeaderActiveBg == 0xE5EAF0 && light.bannerBg == 0xF8FAFC);
    // High-contrast theme uses pure black surfaces with thick bright borders and high-visibility selection.
    CHECK(hc.barBg == 0x000000 && hc.chromeBg == 0x000000 && hc.overlayBg == 0x000000 && hc.menuBg == 0x000000 &&
          hc.paneHeaderActiveBg == 0x000000 && hc.bannerBg == 0x000000);
    CHECK(hc.tabBorderWidth >= 1.5f && hc.overlayBorderWidth >= 2.0f && hc.paneActiveBorderWidth >= 2.0f &&
          hc.bannerBorderWidth >= 2.0f);

    // Every primary UI text/background pair across all three themes meets WCAG AA (>= 4.5:1).
    for (const UiPalette& p : {dark, light, hc}) {
        CHECK(ContrastRatio(p.tabActiveText, p.tabActiveBg) >= 4.5);
        CHECK(ContrastRatio(p.tabInactiveText, p.tabInactiveBg) >= 4.5);
        CHECK(ContrastRatio(p.menuText, p.menuBg) >= 4.5);
        CHECK(ContrastRatio(p.paneHeaderActiveText, p.paneHeaderActiveBg) >= 4.5);
        CHECK(ContrastRatio(p.paneHeaderInactiveText, p.paneHeaderInactiveBg) >= 4.5);
        CHECK(ContrastRatio(p.overlayPromptText, p.overlayBg) >= 4.5);
        CHECK(ContrastRatio(p.overlayItemText, p.overlayBg) >= 4.5);
        CHECK(ContrastRatio(p.overlayBadgeText, p.overlayBg) >= 4.5);
        CHECK(ContrastRatio(p.bannerText, p.bannerBg) >= 4.5);
    }
    // Every High-Contrast pair (including selected rows and borders) meets WCAG AAA (>= 7.0:1).
    CHECK(ContrastRatio(hc.tabActiveText, hc.tabActiveBg) >= 7.0);
    CHECK(ContrastRatio(hc.tabInactiveText, hc.tabInactiveBg) >= 7.0);
    CHECK(ContrastRatio(hc.menuSelectedText, hc.menuSelection) >= 7.0);
    CHECK(ContrastRatio(hc.menuMutedText, hc.menuBg) >= 7.0);
    CHECK(ContrastRatio(hc.paneHeaderActiveText, hc.paneHeaderActiveBg) >= 7.0);
    CHECK(ContrastRatio(hc.overlaySelectedItemText, hc.overlaySelection) >= 7.0);
    CHECK(ContrastRatio(hc.overlaySelectedBadgeText, hc.overlaySelection) >= 7.0);
    CHECK(ContrastRatio(hc.overlayBorder, hc.overlayBg) >= 7.0);
    CHECK(ContrastRatio(hc.bannerText, hc.bannerBg) >= 7.0);
}

// Saving a session as text with secrets removed: lines as written (so a token the terminal wrapped is still whole),
// then what looks like a secret replaced.
static void TestRedactedSessionText() {
    Terminal t(24, 6);  // narrow: the token below wraps over two rows
    t.Feed("$ echo $GITHUB_TOKEN\r\n");
    t.Feed("ghp_0123456789abcdefghijABCDEFGHIJ0123\r\n");
    t.Feed("$ mysql -u root --password=hunter2 db\r\n");
    t.Feed("DB_PASSWORD=s3cr3t!\r\n");
    t.Feed("-----BEGIN OPENSSH PRIVATE KEY-----\r\nb3BlbnNzaC1rZXktdjEAAAAA\r\n-----END OPENSSH PRIVATE KEY-----\r\n");
    t.Feed("git clone https://me:pa55word@example.com/r.git\r\n");
    t.Feed("token eyJhbGciOiJIUzI1.eyJzdWIiOiIxMjM0.SflKxwRJSMeKKF2QT4\r\n");
    t.Feed("Done, 3 files in C:\\work\r\n");
    const std::string text = SessionText(t);
    CHECK(text.find("ghp_0123456789abcdefghijABCDEFGHIJ0123\r\n") != std::string::npos);  // joined again
    CHECK(text.find("\r\n\r\n") == std::string::npos && text.size() > 2 && text.substr(text.size() - 2) == "\r\n");
    int n = 0;
    const std::string clean = RedactSecrets(text, &n);
    for (const char* secret : {"ghp_0123", "hunter2", "s3cr3t", "b3BlbnNzaC1rZXkt", "pa55word", "eyJhbGci"})
        CHECK(clean.find(secret) == std::string::npos);
    CHECK(n == 6);
    CHECK(clean.find("--password=[REDACTED] db") != std::string::npos && clean.find("DB_PASSWORD=[REDACTED]") != std::string::npos);
    CHECK(clean.find("[REDACTED PRIVATE KEY]") != std::string::npos && clean.find("https://me:[REDACTED]@example.com") != std::string::npos);
    // What isn't a secret is kept as it was.
    CHECK(clean.find("$ echo $GITHUB_TOKEN\r\n") != std::string::npos && clean.find("Done, 3 files in C:\\work\r\n") != std::string::npos);
    int none = -1;
    CHECK(RedactSecrets("nothing to see\r\nhere\r\n", &none) == "nothing to see\r\nhere\r\n" && none == 0);
    // The same function the AI assistant masks with.
    CHECK(ai::RedactSecrets("x --token abc") == RedactSecrets("x --token abc"));
    // A session's folder and profile name, which go in the assistant's instructions, are masked the same way: a token
    // in a folder's name, a password in a URL a remote shell reports as its folder.
    const std::string folder = RedactSecrets("C:\\work-ghp_9876543210ZYXWVUTSRQzyxwvutsrq9876\\src");
    CHECK(folder.find("ghp_9876") == std::string::npos && folder.find("C:\\work-") == 0 && folder.find("\\src") != std::string::npos);
    CHECK(RedactSecrets("sftp://me:pa55word@example.com/home").find("pa55word") == std::string::npos);
    CHECK(RedactSecrets("C:\\Users\\me\\Documents") == "C:\\Users\\me\\Documents");
    for (const char* hidden : {R"(curl -u me:pa55word https://x)", R"(curl -s --user "me:pa55word" https://x)", R"(sshpass -p pa55word ssh h)",
                               R"({"Authorization": "Basic pa55word"})", R"(Authorization: Digest username="me", response="pa55word")",
                               R"("password": "a\"pa55word")", "-----BEGIN PGP PRIVATE KEY BLOCK-----\npa55word\n-----END PGP PRIVATE KEY BLOCK-----"})
        CHECK(RedactSecrets(hidden).find("pa55word") == std::string::npos);
    CHECK(RedactSecrets("curl https://example.com:8080/x -o y") == "curl https://example.com:8080/x -o y");
}

// The name a saved session is offered: <tab name>_<section>_<YYYY-MM-DD>_<HH-MM-SS>.txt.
static void TestSessionFileName() {
    std::tm when{};
    when.tm_year = 2026 - 1900;
    when.tm_mon = 11;  // December
    when.tm_mday = 6;
    when.tm_hour = 9;
    when.tm_min = 5;
    when.tm_sec = 7;
    CHECK(SessionFileName("Build server", "SSH", when) == "Build server_SSH_2026-12-06_09-05-07.txt");
    // Characters Windows refuses in names become hyphens: a path as a tab's title, a colon, quotes.
    CHECK(SessionFileName("C:\\WINDOWS\\system32\\cmd.exe", "Command Prompt", when) ==
          "C--WINDOWS-system32-cmd.exe_Command Prompt_2026-12-06_09-05-07.txt");
    CHECK(SessionFileName("me@host: ~/src", "Ubuntu \"WSL\"", when) ==
          "me@host- ~-src_Ubuntu -WSL-_2026-12-06_09-05-07.txt");
    // No section: left out; no name: "Session"; spaces and dots at the ends dropped; long names cut.
    CHECK(SessionFileName("All sessions", "", when) == "All sessions_2026-12-06_09-05-07.txt");
    CHECK(SessionFileName("", "Local", when) == "Session_Local_2026-12-06_09-05-07.txt");
    CHECK(SessionFileName(" ..dots.. ", "x", when) == "dots_x_2026-12-06_09-05-07.txt");
    CHECK(SessionFileName(std::string(100, 'a'), "s", when) == std::string(60, 'a') + "_s_2026-12-06_09-05-07.txt");
    CHECK(SessionFileName("Caf\xC3\xA9 \xF0\x9F\x90\x8D", "Local", when) ==
          "Caf\xC3\xA9 \xF0\x9F\x90\x8D_Local_2026-12-06_09-05-07.txt");  // other characters kept
    // Afternoon, in 24 hours.
    when.tm_hour = 23;
    when.tm_min = 59;
    when.tm_sec = 59;
    CHECK(SessionFileName("t", "s", when) == "t_s_2026-12-06_23-59-59.txt");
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
    // Taller: rows added below, the cursor on its row, as the pseudoconsole does (it writes to rows by number).
    t.Resize(8, 4);
    CHECK(Row(t, 0) == "c" && Row(t, 1) == "d" && Row(t, 2).empty());
    CHECK(t.cursorY() == 1);
    CHECK(t.LineText(t.firstLine()) == U"a");  // still in the scrollback
}

// A change of width re-wraps what the terminal wrapped, and nothing else.
static void TestReflow() {
    {  // a long line, narrower and wider again, the prompt after it following
        Terminal t(10, 5, 100);
        t.Feed("abcdefghijKLMNO\r\n\x1b]133;A\x07$ ");
        CHECK(Row(t, 0) == "abcdefghij" && Row(t, 1) == "KLMNO" && t.cursorY() == 2);
        CHECK(t.commandMarks().size() == 1 && t.commandMarks()[0].promptLine == 2);
        t.Resize(20, 5);
        CHECK(Row(t, 0) == "abcdefghijKLMNO" && Row(t, 1) == "$" && Row(t, 2).empty());
        CHECK(t.cursorX() == 2 && t.cursorY() == 1);
        CHECK(t.commandMarks()[0].promptLine == 1 && t.RemapLine(2) == 1);
        t.Resize(5, 5);
        CHECK(Row(t, 0) == "abcde" && Row(t, 1) == "fghij" && Row(t, 2) == "KLMNO" && Row(t, 3) == "$");
        CHECK(t.cursorX() == 2 && t.cursorY() == 3 && t.commandMarks()[0].promptLine == 3);
        t.Resize(10, 5);
        CHECK(Row(t, 0) == "abcdefghij" && Row(t, 1) == "KLMNO" && Row(t, 2) == "$");
        CHECK(t.cursorX() == 2 && t.cursorY() == 2);
        t.Feed("ok");  // and output goes on where the cursor is
        CHECK(Row(t, 2) == "$ ok");
    }
    {  // a command being typed: the cursor stays at the same character
        Terminal t(10, 4);
        t.Feed("$ 12345678901234");
        CHECK(Row(t, 0) == "$ 12345678" && Row(t, 1) == "901234" && t.cursorX() == 6 && t.cursorY() == 1);
        t.Resize(20, 4);
        CHECK(Row(t, 0) == "$ 12345678901234" && t.cursorX() == 16 && t.cursorY() == 0);
        t.Resize(8, 4);
        CHECK(Row(t, 0) == "$ 123456" && Row(t, 1) == "78901234" && t.cursorX() == 0 && t.cursorY() == 2);
    }
    {  // a full-width coloured bar, ended by moving the cursor: one row however wide, never joined to the next
        Terminal t(10, 4);
        t.Feed("\x1b[1;1H\x1b[46m          \x1b[0m\x1b[2;1H\x1b[45m          \x1b[0m\x1b[3;1Hx");
        const Color cyan = t.GetLine(t.screenTop()).cells[0].bg;
        int narrowest = 10;  // cut cells don't come back (the program draws its bar again)
        for (int width : {20, 6, 14, 10}) {
            t.Resize(width, 4);
            narrowest = std::min(narrowest, width);
            const Line& bar = t.GetLine(t.screenTop());
            const Line& next = t.GetLine(t.screenTop() + 1);
            CHECK(bar.cells[0].bg == cyan && bar.cells[static_cast<size_t>(narrowest - 1)].bg == cyan);
            CHECK(width <= narrowest || bar.cells[static_cast<size_t>(narrowest)].bg == kDefaultColor);
            CHECK(next.cells[0].bg != cyan && next.cells[0].bg != kDefaultColor);
            CHECK(Row(t, 2) == "x" && t.cursorY() == 2);
        }
    }
    {  // a wide character isn't split between rows
        Terminal t(10, 3);
        t.Feed("abcd\xE4\xB8\xAD" "ef");  // U+4E2D at columns 4 and 5
        t.Resize(5, 3);
        CHECK(Row(t, 0) == "abcd");
        CHECK(t.GetLine(t.screenTop() + 1).cells[0].ch == U'\x4E2D' && (t.GetLine(t.screenTop() + 1).cells[0].attrs & kWide));
        CHECK(t.GetLine(t.screenTop() + 1).cells[2].ch == U'e');
    }
    {  // lines in the scrollback are joined again too
        Terminal t(10, 2, 100);
        t.Feed("abcdefghijKLMNO\r\nx\r\ny\r\nz");
        CHECK(t.LineText(t.firstLine()) == U"abcdefghij");
        t.Resize(20, 2);
        CHECK(t.LineText(t.firstLine()) == U"abcdefghijKLMNO" && t.LineText(t.firstLine() + 1) == U"x");
        CHECK(Row(t, 0) == "y" && Row(t, 1) == "z" && t.cursorY() == 1);
    }
    {  // a row kept out of the scroll region (apt's progress bar) is cleared on a resize, for the program to redraw
        Terminal t(20, 5);
        t.Feed("a\r\nb\r\n\x1b[1;4r\x1b[5;1H\x1b[42mProgress\x1b[0m\x1b[3;1H");
        for (int rows : {8, 6}) {
            t.Resize(20, rows);
            for (int y = 0; y < t.rows(); ++y) CHECK(Row(t, y).find("Progress") == std::string::npos);
            CHECK(Row(t, 0) == "a" && Row(t, 1) == "b");
            t.Feed("\x1b[1;" + std::to_string(rows - 1) + "r\x1b[" + std::to_string(rows) + ";1HProgress\x1b[3;1H");
        }
        Terminal plain(20, 5);  // without a scroll region nothing is cleared
        plain.Feed("a\r\n\x1b[5;1Hlast\x1b[2;1H");
        plain.Resize(20, 8);
        CHECK(Row(plain, 4) == "last");
    }
    {  // the alternate screen is cut, not reflowed
        Terminal t(10, 3);
        t.Feed("\x1b[?1049habcdefghijKL");
        t.Resize(20, 3);
        CHECK(Row(t, 0) == "abcdefghij" && Row(t, 1) == "KL");
    }
    {  // the main screen re-wrapped behind it, so that a width change while vim shows leaves no gaps in its lines
        Terminal t(10, 5, 100);
        t.Feed("abcdefghijKLMNOPQRST12345\r\n$ ");
        t.Feed("\x1b[?1049h");
        t.Resize(25, 5);  // wider while the alternate screen shows
        t.Feed("\x1b[?1049l");
        CHECK(Row(t, 0) == "abcdefghijKLMNOPQRST12345" && Row(t, 1) == "$");
        CHECK(t.cursorY() == 1 && t.cursorX() == 2);  // the cursor saved as it switched, after the prompt
        t.Feed("\x1b[?1049h");
        t.Resize(8, 5);  // and narrower
        t.Feed("\x1b[?1049l");
        t.Resize(10, 5);  // back, on the main screen
        CHECK(Row(t, 0) == "abcdefghij" && Row(t, 1) == "KLMNOPQRST" && Row(t, 2) == "12345" && Row(t, 3) == "$");
        CHECK(t.cursorY() == 3 && t.cursorX() == 2);
    }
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
    Json odd;
    CHECK(Json::Parse(R"(["\ud800", "\ud83d\ude00", "\udc00x"])", odd, &err) && odd.at(0).asString() == "\xEF\xBF\xBD" &&
          odd.at(1).asString() == "\xF0\x9F\x98\x80" && odd.at(2).asString() == "\xEF\xBF\xBDx");
    CHECK(DecodeUtf8("\xC0\xAF").find(U'/') == std::u32string::npos && DecodeUtf8("\xED\xA0\x80").find(char32_t{0xD800}) == std::u32string::npos);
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
    CHECK(SectionNameFor(make("Python", "python.exe")) == "Python");

    // The built-in sections are present, in order, with nothing installed or open.
    std::vector<std::unique_ptr<Tab>> tabs;
    auto none = BuildSections({}, tabs);
    CHECK(none.size() == 3 && none[0].name == "PowerShell" && none[1].name == "Command Prompt" && none[2].name == "WSL");
    // Plugins' come after, unless they are there already.
    auto more = BuildSections({}, tabs, {}, {}, {{"Git Bash", 0xF05032, "Not installed", {}, false}, {"WSL", 0, "", {}, false}});
    CHECK(more.size() == 4 && more[3].name == "Git Bash" && more[3].emptyHint == "Not installed" && more[2].color != 0);

    std::vector<Profile> profiles = {make("Python", "python.exe"), make("Windows PowerShell", "powershell.exe"),
                                     make("Command Prompt", "cmd.exe"), make("PowerShell 7", "pwsh.exe"),
                                     make("Hidden", "hidden.exe")};
    profiles[4].hidden = true;
    tabs.push_back(std::make_unique<Tab>());
    tabs.back()->section = "Removed";
    auto s = BuildSections(profiles, tabs);
    CHECK(s.size() == 5 && (s[0].profiles == std::vector<size_t>{1, 3}));
    CHECK(s.size() == 5 && (s[1].profiles == std::vector<size_t>{2}));
    CHECK(s.size() == 5 && s[3].name == "Python" && s[4].name == "Removed");
    // A plugin's profile names its section.
    Profile fromPlugin = make("SSH: Web", "ssh.exe web", "ssh");
    fromPlugin.section = "Remote";
    CHECK(SectionNameFor(fromPlugin) == "Remote");
}

// Starting at sign-in: a Run value of the test's own name (not the real one), and Task Manager's switch for it.
static void TestStartAtLogin() {
    const wchar_t* name = L"Termi-nous core_tests";
    const wchar_t* run = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    const wchar_t* approved = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";
    auto runValue = [&] {
        wchar_t buf[2048] = {};
        DWORD size = sizeof(buf);
        return RegGetValueW(HKEY_CURRENT_USER, run, name, RRF_RT_REG_SZ, nullptr, buf, &size) == ERROR_SUCCESS
                   ? std::wstring(buf) : std::wstring(L"(none)");
    };
    auto hasApproved = [&] {
        return RegGetValueW(HKEY_CURRENT_USER, approved, name, RRF_RT_ANY, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
    };
    auto setRun = [&](const std::wstring& value) {
        RegSetKeyValueW(HKEY_CURRENT_USER, run, name, REG_SZ, value.c_str(),
                        static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
    };
    auto setApproved = [&](BYTE first) {
        BYTE data[12] = {first};
        RegSetKeyValueW(HKEY_CURRENT_USER, approved, name, REG_BINARY, data, sizeof(data));
    };

    std::string error;
    CHECK(SetStartAtLogin(false, &error, name));  // off already: still fine
    CHECK(!StartsAtLogin(name));
    CHECK(SetStartAtLogin(true, &error, name));
    CHECK(StartsAtLogin(name));
    const std::wstring command = StartAtLoginCommand();
    CHECK(runValue() == command);
    CHECK(command.front() == L'"' && command.size() > 12 && command.substr(command.size() - 12) == L"\" --at-login");

    // Turned off and on again in Task Manager, which keeps the Run value.
    setApproved(3);
    CHECK(!StartsAtLogin(name));
    setApproved(2);
    CHECK(StartsAtLogin(name));
    // Turned off there, then on here: Task Manager's record goes, so Windows starts it.
    setApproved(7);
    CHECK(!StartsAtLogin(name));
    CHECK(SetStartAtLogin(true, &error, name));
    CHECK(StartsAtLogin(name) && !hasApproved());

    // The program it named was moved: pointed at this copy. Another copy that is still there: left alone.
    setRun(L"\"C:\\nowhere-tn\\Termi-nous.exe\" --at-login");
    RefreshStartAtLogin(name);
    CHECK(runValue() == command);
    std::wstring windows(MAX_PATH, L'\0');
    windows.resize(GetSystemDirectoryW(windows.data(), MAX_PATH));
    const std::wstring other = L"\"" + windows + L"\\cmd.exe\" --at-login";
    setRun(other);
    RefreshStartAtLogin(name);
    CHECK(runValue() == other);

    setApproved(3);
    CHECK(SetStartAtLogin(false, &error, name));
    CHECK(!StartsAtLogin(name) && runValue() == L"(none)" && !hasApproved());
}

// The command line's requests for a session, and Explorer's menu (under a verb of the test's own).
static void TestShellIntegration() {
    LaunchRequest r = ParseLaunchArgs({"Termi-nous.exe", "--dir", "C:\\Users\\me\\src", "--profile", "Ubuntu"});
    CHECK(r.dir == "C:\\Users\\me\\src" && r.profile == "Ubuntu" && !r.empty());
    CHECK(ParseLaunchArgs({"x", "--dir", "C:\""}).dir == "C:\\");  // Explorer's "C:\" for a drive
    CHECK(ParseLaunchArgs({"x", "--dir", "D:\\work\\"}).dir == "D:\\work");
    CHECK(ParseLaunchArgs({"x", "--at-login"}).empty() && ParseLaunchArgs({"x", "--dir"}).empty());
    CHECK(ParseLaunchArgs({"x", "-p", "Command Prompt"}).profile == "Command Prompt");
    const LaunchRequest back = DecodeLaunchRequest(EncodeLaunchRequest(r));
    CHECK(back.dir == r.dir && back.profile == r.profile);
    CHECK(DecodeLaunchRequest("no newline").empty() && DecodeLaunchRequest("a\nb\nc\nd").profile.empty());
    // A workspace: on the command line, and on to the copy running; the older form, without one, still read.
    const LaunchRequest w = ParseLaunchArgs({"x", "--workspace", "Morning checks"});
    CHECK(w.workspace == "Morning checks" && !w.empty() && ParseLaunchArgs({"x", "-w", "A"}).workspace == "A");
    const LaunchRequest wBack = DecodeLaunchRequest(EncodeLaunchRequest(w));
    CHECK(wBack.workspace == "Morning checks" && wBack.dir.empty() && wBack.profile.empty());
    CHECK(EncodeLaunchRequest(r) == "C:\\Users\\me\\src\nUbuntu" && DecodeLaunchRequest("d\np").workspace.empty());
    LaunchRequest twoLines = r;
    twoLines.profile = "Ubuntu\nMorning checks";  // would be read as a workspace
    CHECK(DecodeLaunchRequest(EncodeLaunchRequest(twoLines)).workspace.empty());

    const wchar_t* verb = L"TermiNousCoreTests";
    auto command = [&](const wchar_t* place) {
        wchar_t buf[2048] = {};
        DWORD size = sizeof(buf);
        const std::wstring key = std::wstring(L"Software\\Classes\\") + place + L"\\shell\\" + verb + L"\\command";
        return RegGetValueW(HKEY_CURRENT_USER, key.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, buf, &size) == ERROR_SUCCESS
                   ? std::wstring(buf) : std::wstring(L"(none)");
    };
    std::string error;
    CHECK(SetExplorerMenu(false, &error, verb) && !ExplorerMenuInstalled(verb));
    CHECK(SetExplorerMenu(true, &error, verb) && ExplorerMenuInstalled(verb));
    const std::wstring expected = ExplorerMenuCommand();
    CHECK(command(L"Directory") == expected && command(L"Directory\\Background") == expected &&
          command(L"Drive") == expected);
    CHECK(expected.find(L"\" --dir \"%V\"") != std::wstring::npos);
    // Moved: pointed at this copy.
    const std::wstring key = std::wstring(L"Software\\Classes\\Directory\\shell\\") + verb + L"\\command";
    const std::wstring gone = L"\"C:\\nowhere-tn\\Termi-nous.exe\" --dir \"%V\"";
    RegSetKeyValueW(HKEY_CURRENT_USER, key.c_str(), nullptr, REG_SZ, gone.c_str(),
                    static_cast<DWORD>((gone.size() + 1) * sizeof(wchar_t)));
    RefreshExplorerMenu(verb);
    CHECK(command(L"Directory") == expected);
    CHECK(SetExplorerMenu(false, &error, verb) && !ExplorerMenuInstalled(verb) && command(L"Drive") == L"(none)");
}

// The Jump List: which profiles get a task, and the list Windows keeps for this program (core_tests.exe's own).
static void TestJumpList() {
    std::vector<Profile> profiles(6);
    profiles[0].name = "Windows PowerShell";
    profiles[1].name = "Hidden";
    profiles[1].hidden = true;
    profiles[2].name = "Serial";
    profiles[2].chooseVariant = true;
    profiles[3].name = "Odd \"quoted\"";
    profiles[4].name = "Ubuntu (WSL)";
    profiles[5].name = "Admin";
    profiles[5].elevated = ElevatedShell::Cmd;
    const auto tasks = JumpListTasks(profiles);
    CHECK(tasks.size() == 2 && tasks[0].profile == "Windows PowerShell" && tasks[1].title == "Ubuntu (WSL)");
    CHECK(JumpListTasks(profiles, 1).size() == 1);
    {
        // Two plugins' hosts by one name (RDP and VNC to one computer): each task by its guid, and each guid found.
        std::vector<Profile> shared(2);
        shared[0].name = shared[1].name = "Backups";
        shared[0].guid = "plugin:rdp:host:Backups";
        shared[1].guid = "plugin:vnc:host:Backups";
        const auto both = JumpListTasks(shared);
        CHECK(both.size() == 2 && both[0].profile == shared[0].guid && both[1].profile == shared[1].guid &&
              both[1].title == "Backups");
        Settings s;
        s.profiles = shared;
        CHECK(s.FindProfile("plugin:vnc:host:Backups") == &s.profiles[1] && s.FindProfile("Backups") == &s.profiles[0]);
    }
    // Workspaces after the profiles, at most five, with names a command line can carry.
    const auto withWs = JumpListTasks(profiles, 10, {"Dev", "Bad \"one\"", "B", "C", "D", "E", "F"});
    CHECK(withWs.size() == 7 && withWs[2].workspace == "Dev" && withWs[2].title == "Workspace: Dev" &&
          withWs[2].profile.empty() && withWs[3].workspace == "B" && withWs[6].workspace == "E");

    // launchers.json, for the PowerToys Run plugin: the same profiles, with no limit and their sections, and every
    // workspace a command line can carry.
    profiles[4].kind = "wsl";
    Json index;
    CHECK(Json::Parse(LaunchIndexJson(profiles, {"Dev", "Bad \"one\"", "B", "C", "D", "E", "F"}, "C:\\T\\Termi-nous.exe"),
                      index));
    CHECK(index["version"].asInt(0) == 1 && index["exe"].asString() == "C:\\T\\Termi-nous.exe");
    CHECK(index["profiles"].size() == 2 && index["profiles"].at(0)["name"].asString() == "Windows PowerShell" &&
          index["profiles"].at(0)["section"].asString() == "PowerShell" &&
          index["profiles"].at(1)["section"].asString() == "WSL");
    CHECK(index["workspaces"].size() == 6 && index["workspaces"].at(5).asString() == "F");
    // Which can start in a folder: this PC's shells and WSL, not a plugin's session.
    CHECK(index["profiles"].at(0)["folder"].asBool(false) && index["profiles"].at(1)["folder"].asBool(false));
    profiles[4].pluginProfile = "host:x";
    CHECK(Json::Parse(LaunchIndexJson(profiles, {}, "C:\\T\\Termi-nous.exe"), index) &&
          !index["profiles"].at(1)["folder"].asBool(false));

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const auto startedAt = std::filesystem::file_time_type::clock::now() - std::chrono::seconds(2);
    std::string error;
    const std::string title = "TN core_tests " + std::to_string(GetCurrentProcessId());
    CHECK(UpdateJumpList({{title, "Command Prompt"}, {title + " ws", "", "Dev box"}}, &error));
    // Windows keeps it in a file of its own, which holds the task's name and its arguments.
    wchar_t appData[MAX_PATH] = {};
    GetEnvironmentVariableW(L"APPDATA", appData, MAX_PATH);
    const std::filesystem::path folder =
        std::filesystem::path(appData) / L"Microsoft" / L"Windows" / L"Recent" / L"CustomDestinations";
    auto utf16 = [](const std::string& s) {
        std::string out;
        for (wchar_t c : Utf8ToWide(s)) {
            out += static_cast<char>(c & 0xFF);
            out += static_cast<char>(c >> 8);
        }
        return out;
    };
    bool found = false;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(folder, ec)) {
        if (entry.last_write_time(ec) < startedAt) continue;
        std::ifstream in(entry.path(), std::ios::binary);
        const std::string data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        found = found || (data.find(utf16(title)) != std::string::npos &&
                          data.find(utf16("--profile \"Command Prompt\"")) != std::string::npos &&
                          data.find(utf16("--workspace \"Dev box\"")) != std::string::npos);
    }
    CHECK(found);
    CHECK(UpdateJumpList({}, &error));  // taken away again
    CoUninitialize();
}

// Named workspaces: names, saving over one of the same name in its place, finding in any case, deleting.
// Updates from the GitHub releases: versions compared, GitHub's answer read, and what is refused.
static void TestUpdates() {
    using namespace tn::update;
    CHECK(CompareVersions("0.1.4", "0.1.3") > 0 && CompareVersions("v0.1.3", "0.1.3") == 0 &&
          CompareVersions("0.1.10", "0.1.9") > 0 && CompareVersions("0.2", "0.1.99") > 0 &&
          CompareVersions("1.0", "1.0.0") == 0 && CompareVersions("0.1.3", "0.1.4") < 0);
    // A prerelease (TERMINOUS_VERSION writes it after a space) is older than its release.
    CHECK(CompareVersions("0.1.4", "0.1.4 beta") > 0 && CompareVersions("0.1.4-beta", "0.1.4") < 0 &&
          CompareVersions("0.1.4-beta", "0.1.4-alpha") > 0 && CompareVersions("0.1.4+build.7", "0.1.4") == 0);
    CHECK(CompareVersions("latest", "0.1.3") < 0 && CompareVersions("0.0.1", "") > 0 && CompareVersions("x", "y") == 0);
    std::vector<int> numbers;
    std::string pre;
    CHECK(ParseVersion("v12.0.3-rc.1", numbers, pre) && numbers == std::vector<int>({12, 0, 3}) && pre == "rc.1");
    CHECK(!ParseVersion("v", numbers, pre) && !ParseVersion("99999999999.1", numbers, pre));

    const std::string hash = "5f1566c580dcd206a55d21f53df5780f5e9e987264bb7b835aa2cf0e96389cb6";
    const std::string url = "https://github.com/LukeBoland/Termi-nous/releases/download/v0.1.5/Termi-nous-0.1.5-win64.msi";
    const auto answer = [&](const std::string& asset, const std::string& extra = {}) {
        return R"({"tag_name": "v0.1.5", "name": "Termi-nous v0.1.5", "draft": false, "prerelease": false,
                   "html_url": "https://github.com/LukeBoland/Termi-nous/releases/tag/v0.1.5",
                   "body": "## Termi-nous v0.1.5\n\n### Fixes\n- **Hosts:** fixed `x`.\n\n### Installer\n- **SHA-256:** `)" +
               std::string(64, 'A') + R"(`", "assets": [)" + asset + "]" + extra + "}";
    };
    const std::string msi = R"({"name": "Termi-nous-0.1.5-win64.msi", "size": 4431872, "digest": "sha256:)" + hash +
                            R"(", "browser_download_url": ")" + url + R"("})";
    Release r;
    std::string error;
    CHECK(ParseLatestRelease(answer(R"({"name": "notes.txt", "size": 5, "browser_download_url": "x"}, )" + msi), r, error));
    CHECK(r.tag == "v0.1.5" && r.version == "0.1.5" && r.assetName == "Termi-nous-0.1.5-win64.msi" && r.assetUrl == url &&
          r.assetSize == 4431872 && r.sha256 == hash && r.page.find("/tag/v0.1.5") != std::string::npos);
    // Without a digest, the SHA-256 in the notes (any case, made lowercase).
    std::string noDigest = msi;
    noDigest.replace(noDigest.find("sha256:"), 7 + 64, "");
    CHECK(ParseLatestRelease(answer(noDigest), r, error) && r.sha256 == std::string(64, 'a'));
    // Refused: no installer, a download from elsewhere, no SHA-256 at all, a prerelease, a believable size only.
    CHECK(!ParseLatestRelease(answer(""), r, error) && error.find("no Windows installer") != std::string::npos);
    std::string elsewhere = msi;
    elsewhere.replace(elsewhere.find("https://github.com/LukeBoland"), 29, "https://github.com/Someone");
    CHECK(!ParseLatestRelease(answer(elsewhere), r, error) && error.find("isn't from this project") != std::string::npos);
    std::string unchecked = R"({"tag_name": "v0.1.5", "assets": [)" + noDigest + "]}";
    CHECK(!ParseLatestRelease(unchecked, r, error) && error.find("SHA-256") != std::string::npos);
    CHECK(!ParseLatestRelease(answer(msi, R"(, "prerelease": true)"), r, error));
    std::string huge = msi;
    huge.replace(huge.find("4431872"), 7, "9999999999");
    CHECK(!ParseLatestRelease(answer(huge), r, error));
    std::string slashed = msi;
    slashed.replace(slashed.find("Termi-nous-0.1.5-win64.msi"), 26, "Termi-nous-..\\\\x-win64.msi");
    CHECK(!ParseLatestRelease(answer(slashed), r, error));
    CHECK(!ParseLatestRelease("{", r, error) && !ParseLatestRelease("[]", r, error) &&
          !ParseLatestRelease(R"({"tag_name": "nightly"})", r, error));

    CHECK(TrustedDownloadUrl(url) && !TrustedDownloadUrl("http://github.com/LukeBoland/Termi-nous/releases/download/a.msi") &&
          !TrustedDownloadUrl("https://github.com/LukeBoland/Termi-nous/releases/download/") &&
          !TrustedDownloadUrl("https://github.com/LukeBoland/Termi-nous/releases/download/../../x/a.msi") &&
          !TrustedDownloadUrl("https://github.com/LukeBoland/Termi-nous/releases/download/v1/a.msi?x=1") &&
          !TrustedDownloadUrl("https://github.com.evil/LukeBoland/Termi-nous/releases/download/v1/a.msi"));
    CHECK(IsSha256Hex(hash) && !IsSha256Hex(hash.substr(1)) && !IsSha256Hex(std::string(64, 'g')));

    // The notes for the dialog: no Markdown marks, the installer's details left out, and kept short.
    const std::string notes = NotesSummary("## Termi-nous v0.1.5\r\n\r\n### Fixes\n- **Hosts:** fixed `x`.\n\n\n"
                                           "### Installer\n- **SHA-256:** `abc`\n", 500);
    CHECK(notes == "Termi-nous v0.1.5\n\nFixes\n- Hosts: fixed x.");
    const std::string longNotes = NotesSummary(std::string(300, 'a') + "\n" + std::string(300, 'b'), 400);
    CHECK(longNotes.size() <= 405 && longNotes.size() > 300 && longNotes.substr(longNotes.size() - 3) == "...");
    CHECK(NotesSummary("", 10).empty());

    // When the last check was made, kept in settings.json, and whether the check at start is due: at most once a day.
    const std::time_t noon = 1797076800;  // 2026-12-12T12:00:00Z
    CHECK(FormatCheckTime(noon) == "2026-12-12T12:00:00Z");
    std::time_t parsed = 0;
    CHECK(ParseCheckTime("2026-12-12T12:00:00Z", parsed) && parsed == noon);
    CHECK(!ParseCheckTime("", parsed) && !ParseCheckTime("2026-12-12 12:00:00", parsed) &&
          !ParseCheckTime("2026-02-30T12:00:00Z", parsed) && !ParseCheckTime("2026-12-12T12:00:00+01:00", parsed) &&
          !ParseCheckTime("1969-12-31T23:59:59Z", parsed) && !ParseCheckTime("2026-1a-12T12:00:00Z", parsed));
    CHECK(CheckDue("", noon) && CheckDue("yesterday", noon));
    CHECK(!CheckDue("2026-12-12T12:00:00Z", noon) && !CheckDue("2026-12-11T12:00:01Z", noon) &&
          CheckDue("2026-12-11T12:00:00Z", noon) && CheckDue("2026-11-01T00:00:00Z", noon));
    // A clock set back: a check "tomorrow" is soon enough, one weeks ahead isn't believed.
    CHECK(!CheckDue("2026-12-13T11:00:00Z", noon) && CheckDue("2027-01-20T00:00:00Z", noon));
    tn::Settings parsedSettings = tn::ParseSettings([] {
        tn::Json root;
        tn::Json::Parse(R"({"checkForUpdates": false, "lastUpdateCheck": "2026-12-12T12:00:00Z"})", root);
        return root;
    }());
    CHECK(!parsedSettings.checkForUpdates && parsedSettings.lastUpdateCheck == "2026-12-12T12:00:00Z");
    CHECK(tn::Settings{}.checkForUpdates && tn::Settings{}.lastUpdateCheck.empty());

    // The SHA-256 of a file, and where downloads go. This test program wasn't installed by the installer.
    const std::wstring folder = DownloadFolder();
    CHECK(GetFileAttributesW(folder.c_str()) & FILE_ATTRIBUTE_DIRECTORY);
    const std::wstring file = folder + L"\\core_tests_sha.txt";
    {
        std::ofstream out(file, std::ios::binary);
        out << "abc";
    }
    std::string sha;
    CHECK(FileSha256(file, sha, error) && sha == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    DeleteFileW(file.c_str());
    CHECK(!FileSha256(file, sha, error) && !error.empty());
    CHECK(!InstalledByInstaller());
    // A path cmd.exe would read something into is refused before anything runs.
    CHECK(!StartInstaller(L"C:\\a%PATH%.msi", L"C:\\T\\Termi-nous.exe", nullptr, error) &&
          !StartInstaller(L"C:\\a.msi", L"C:\\\"T\\Termi-nous.exe", nullptr, error));

    // Where the release is asked for: GitHub's API, unless a test points it elsewhere. An address that isn't HTTPS is
    // refused before anything is sent.
    SetReleaseCheckUrlForTests("");
    CHECK(ReleaseCheckUrl() == "https://api.github.com/repos/LukeBoland/Termi-nous/releases/latest");
    SetReleaseCheckUrlForTests("http://update.invalid/releases/latest");
    CHECK(ReleaseCheckUrl() == "http://update.invalid/releases/latest");
    {
        Release none;
        error.clear();
        CHECK(!FetchLatestRelease(none, error) && error.rfind("Not an HTTPS address", 0) == 0);
    }
    SetReleaseCheckUrlForTests("");

    // Against GitHub itself, only when asked (TN_NETWORK_TEST=1): the newest release read, its installer downloaded
    // and checked, a stopped download leaving nothing, and a SHA-256 that doesn't match refused.
    if (GetEnvironmentVariableW(L"TN_NETWORK_TEST", nullptr, 0) == 0) return;
    {
        // Somewhere that doesn't answer, and a project with no releases: both fail, saying why.
        Release none;
        SetReleaseCheckUrlForTests("https://update.invalid/releases/latest");
        error.clear();
        CHECK(!FetchLatestRelease(none, error) && !error.empty());
        std::printf("  update.invalid: %s\n", error.c_str());
        SetReleaseCheckUrlForTests("https://api.github.com/repos/LukeBoland/no-such-project/releases/latest");
        error.clear();
        CHECK(!FetchLatestRelease(none, error) && error == "GitHub has no release to offer.");
        SetReleaseCheckUrlForTests("");
        error.clear();
    }
    Release latest;
    CHECK(FetchLatestRelease(latest, error));
    std::printf("  newest release: %s, %s, %llu bytes, sha256 %s%s%s\n", latest.tag.c_str(), latest.assetName.c_str(),
                static_cast<unsigned long long>(latest.assetSize), latest.sha256.c_str(), error.empty() ? "" : ", ",
                error.c_str());
    if (latest.assetName.empty()) return;
    const std::wstring msiPath = folder + L"\\core_tests_" + tn::Utf8ToWide(latest.assetName);
    uint64_t lastDone = 0, calls = 0;
    std::atomic<bool> cancel{false};
    CHECK(DownloadInstaller(latest, msiPath, [&](uint64_t done, uint64_t total) {
        lastDone = done;
        ++calls;
        CHECK(total == latest.assetSize);
    }, cancel, error));
    CHECK(lastDone == latest.assetSize && calls > 1 && FileSha256(msiPath, sha, error) && sha == latest.sha256);
    DeleteFileW(msiPath.c_str());
    // Stopped partway: nothing left behind, not even the partial file.
    CHECK(!DownloadInstaller(latest, msiPath, [&](uint64_t done, uint64_t) { if (done > 100000) cancel = true; }, cancel,
                             error) && error == "Stopped.");
    CHECK(GetFileAttributesW(msiPath.c_str()) == INVALID_FILE_ATTRIBUTES &&
          GetFileAttributesW((msiPath + L".part").c_str()) == INVALID_FILE_ATTRIBUTES);
    cancel = false;
    Release wrong = latest;
    wrong.sha256 = std::string(64, '0');
    CHECK(!DownloadInstaller(wrong, msiPath, nullptr, cancel, error) && error.find("SHA-256") != std::string::npos &&
          GetFileAttributesW(msiPath.c_str()) == INVALID_FILE_ATTRIBUTES);
}

static void TestNamedWorkspaces() {
    CHECK(CleanWorkspaceName("  Morning checks ") == "Morning checks");
    CHECK(CleanWorkspaceName("   ").empty() && CleanWorkspaceName("a \"b\"").empty() &&
          CleanWorkspaceName("tab\there").empty() && CleanWorkspaceName(std::string(81, 'x')).empty());
    CHECK(CleanWorkspaceName("ends\\") == "ends" && CleanWorkspaceName("Caf\xC3\xA9") == "Caf\xC3\xA9");

    // Layouts as SerializeWorkspace makes them, from real tabs.
    auto layout = [](const std::vector<std::string>& titles, int active) {
        std::vector<std::unique_ptr<Tab>> tabs;
        for (const std::string& title : titles) {
            auto tab = std::make_unique<Tab>();
            tab->title = title;
            tab->root = std::make_unique<SplitNode>();
            tabs.push_back(std::move(tab));
        }
        return SerializeWorkspace(tabs, static_cast<size_t>(active));
    };
    Json book = Json::MakeObject();
    CHECK(WorkspaceNames(book).empty() && !FindWorkspace(book, "x"));
    book = PutWorkspace(book, "Dev", layout({"api", "web"}, 1));
    book = PutWorkspace(book, "Ops", layout({"prod"}, 0));
    book = PutWorkspace(book, "Logs", layout({"a", "b", "c"}, 2));
    CHECK(WorkspaceNames(book) == std::vector<std::string>({"Dev", "Ops", "Logs"}));
    const Json* dev = FindWorkspace(book, "dEV");
    CHECK(dev && (*dev)["tabs"].size() == 2 && (*dev)["activeTab"].asInt() == 1 &&
          (*dev)["tabs"].at(1)["title"].asString() == "web");
    // Saved again under the same name in another case: replaced where it was, keeping the new spelling.
    book = PutWorkspace(book, "ops", layout({"prod", "stage"}, 1));
    CHECK(WorkspaceNames(book) == std::vector<std::string>({"Dev", "ops", "Logs"}));
    CHECK(FindWorkspace(book, "OPS")->operator[]("tabs").size() == 2);
    // Through the file's text and back.
    Json reread;
    CHECK(Json::Parse(book.Dump(2), reread) && WorkspaceNames(reread).size() == 3);
    book = RemoveWorkspace(book, "DEV");
    CHECK(WorkspaceNames(book) == std::vector<std::string>({"ops", "Logs"}) && !FindWorkspace(book, "Dev"));
    CHECK(WorkspaceNames(RemoveWorkspace(book, "nothing")).size() == 2);
    // Something that isn't a book reads as an empty one.
    Json odd;
    CHECK(Json::Parse("{\"workspaces\": 3}", odd) && WorkspaceNames(odd).empty() &&
          WorkspaceNames(PutWorkspace(odd, "A", layout({"t"}, 0))).size() == 1);
    // A split with half of it missing: the half that is there takes its place, and only that pane is made.
    int made = 0;
    const auto makePane = [&](const Json&) {
        return std::make_shared<PaneSession>(++made, Profile(), 10, 3, 10, std::vector<Trigger>{}, "");
    };
    for (const char* half : {R"({"type": "split", "first": {"type": "pane"}})", R"({"type": "split", "second": {"type": "pane"}})"}) {
        Json saved;
        made = 0;
        CHECK(Json::Parse(half, saved));
        const auto tree = BuildPaneTree(saved, makePane);
        CHECK(tree && tree->isLeaf() && made == 1);
    }
    CHECK(!BuildPaneTree(Json("x"), makePane));
}

// Windows Terminal's settings: what is brought over, and what is left out.
static void TestWtImport() {
    Json wt;
    const bool parsed = Json::Parse(R"JSON({
        // Windows Terminal's settings are JSONC too
        "profiles": {
            "defaults": {"font": {"face": "Cascadia Mono", "size": 11}, "startingDirectory": "%USERPROFILE%"},
            "list": [
                {"name": "Windows PowerShell", "commandline": "%SystemRoot%\\System32\\WindowsPowerShell\\v1.0\\powershell.exe"},
                {"name": "My PS", "commandline": "C:\\WINDOWS\\system32\\cmd.exe"},
                {"name": "Ubuntu", "source": "Microsoft.WSL", "guid": "{1}"},
                {"name": "Hidden one", "commandline": "x.exe", "hidden": true},
                {"name": "Build box", "commandline": "ssh.exe me@build", "guid": "{2}", "tabColor": "#FF8800",
                 "colorScheme": {"light": "One Half Light", "dark": "Night Owl"}, "icon": "B"},
                {"name": "Debian (custom)", "commandline": "wsl.exe -d Debian", "fontFace": "Consolas", "fontSize": 13,
                 "startingDirectory": "~", "icon": "C:\\icons\\debian.png", "colorScheme": "Campbell"}
            ]
        },
        "schemes": [
            {"name": "Night Owl", "foreground": "#D6DEEB", "background": "#011627", "brightWhite": "#FFFFFF"},
            {"name": "One Half Dark", "foreground": "#DCDFE4"}
        ]
    })JSON", wt);
    CHECK(parsed);
    std::vector<Profile> have(2);
    have[0].name = "Windows PowerShell";
    have[1].name = "Command Prompt";
    have[1].commandLine = "c:\\windows\\system32\\cmd.exe";
    std::vector<ColorScheme> schemes(1);
    schemes[0].name = "One Half Dark";
    const WtImport got = ImportWindowsTerminal(wt, have, schemes);
    CHECK(got.profiles.size() == 2 && got.schemes.size() == 1);
    CHECK((got.alreadyThere == std::vector<std::string>{"Windows PowerShell", "My PS", "One Half Dark"}));
    CHECK((got.generated == std::vector<std::string>{"Ubuntu"}));
    const Json& ssh = got.profiles.at(0);
    CHECK(ssh["name"].asString() == "Build box" && ssh["kind"].asString() == "ssh" && ssh["guid"].asString() == "{2}");
    CHECK(ssh["colorScheme"].asString() == "Night Owl" && ssh["tabColor"].asString() == "#FF8800" &&
          ssh["icon"].asString() == "B");
    CHECK(ssh["fontFace"].asString() == "Cascadia Mono" && ssh["fontSize"].asNumber(0) == 11 &&
          ssh["startingDirectory"].asString() == "%USERPROFILE%");  // from the defaults
    const Json& wsl = got.profiles.at(1);
    CHECK(wsl["kind"].asString() == "wsl" && wsl["fontFace"].asString() == "Consolas" && wsl["fontSize"].asNumber(0) == 13);
    CHECK(wsl["startingDirectory"].isNull() && wsl["icon"].isNull() && wsl["colorScheme"].asString() == "Campbell");
    CHECK(wsl["commandline"].asString() == "wsl.exe -d Debian");  // in Termi-nous's form
    const Json& owl = got.schemes.at(0);
    CHECK(owl["name"].asString() == "Night Owl" && owl["background"].asString() == "#011627" &&
          owl["brightWhite"].asString() == "#FFFFFF" && owl["red"].isNull());
    // A list of profiles without defaults (the older form) works as well.
    Json older;
    const bool parsedOlder = Json::Parse(R"({"profiles": [{"name": "A", "commandline": "a.exe"}]})", older);
    CHECK(parsedOlder);
    CHECK(ImportWindowsTerminal(older, {}, {}).profiles.size() == 1);
}

static void TestHiddenSections() {
    std::vector<std::unique_ptr<Tab>> tabs;
    auto names = [&](const std::vector<std::string>& order, const std::vector<std::string>& hidden) {
        std::string s;
        for (const auto& section : BuildSections({}, tabs, order, hidden)) s += (section.hidden ? "-" : "") + section.name + ";";
        return s;
    };
    CHECK(names({}, {"Git Bash", "Serial", "Telnet", "Nonsense"}) == "PowerShell;Command Prompt;WSL;");
    CHECK(names({"WSL"}, {"PowerShell", "Serial"}) == "WSL;Command Prompt;");
    // One with open sessions can still be reached, after the others, so that their keys don't change.
    tabs.push_back(std::make_unique<Tab>());
    tabs.back()->section = "Git Bash";
    CHECK(names({}, {"Git Bash", "Serial", "Telnet"}) == "PowerShell;Command Prompt;WSL;-Git Bash;");
    tabs.clear();
    const std::vector<std::string> all = {"PowerShell", "Command Prompt", "Git Bash", "WSL", "Serial", "Telnet", "SSH"};
    CHECK(BuildSections({}, tabs, {}, all).size() == 3);  // hiding everything hides nothing
    Json root;
    CHECK(Json::Parse(R"({"hiddenSections": ["SSH", "Serial"]})", root));
    CHECK((ParseSettings(root).hiddenSections == std::vector<std::string>{"SSH", "Serial"}));
}

static void TestShortcutSettings() {
    // Every default is valid, unique, described, and survives being saved; or "none", for an action without one
    // until the user gives it one.
    std::map<KeyChord, std::string> seen;
    Json keys = Json::MakeObject(), root = Json::MakeObject();
    size_t withKeys = 0;
    for (const auto& info : ShortcutList()) {
        KeyChord chord, again;
        if (std::string(info.chord) == "none") {
            CHECK(info.label[0] != 0);
            continue;
        }
        ++withKeys;
        CHECK(ParseKeyChord(info.chord, chord) && ValidateShortcut(chord, false).empty());
        CHECK(seen.emplace(chord, info.action).second && info.label[0] != 0);
        CHECK(ParseKeyChord(KeyChordToConfig(chord), again) && again == chord);
        keys.set(info.action, KeyChordToConfig(chord));
    }
    root.set("keybindings", keys);
    CHECK(ParseSettings(root).keybindings == ParseSettings(Json::MakeObject()).keybindings);
    CHECK(ParseSettings(root).keybindings.size() == withKeys && withKeys + 2 <= ShortcutList().size());

    // Changed in the Settings window: only that is written, and what was there of a plugin stays.
    {
        const KeyChord a{kModCtrl | kModAlt, 'A'}, b{kModCtrl | kModAlt, 'B'};
        Json was;
        CHECK(Json::Parse(R"({"ssh.hosts": "none", "gone.thing": "ctrl+alt+q", "copy": "ctrl+alt+a"})", was));
        const Json now = ChangedKeybindings(was, {{"copy", a}, {"find", a}, {"vnc.hosts", a}}, {{"copy", b}, {"find", a}, {"new.one", b}});
        CHECK(now.objectSize() == 5 && now["ssh.hosts"].asString() == "none" && now["gone.thing"].asString() == "ctrl+alt+q");
        CHECK(now["copy"].asString() == KeyChordToConfig(b) && now["vnc.hosts"].asString() == "none" && now["new.one"].asString() == KeyChordToConfig(b));
        CHECK(ChangedKeybindings(Json(), {}, {{"copy", a}}).objectSize() == 1);
    }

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

// Scrolled up, output arriving below leaves the view where it is; at the bottom, the view follows the output.
// Selections from several panes: split into lines for a diff, and copied together under their panes' names.
static void TestSelectionsAcrossPanes() {
    CHECK(SplitLines(U"a\r\nb\nc") == (std::vector<std::u32string>{U"a", U"b", U"c"}));
    CHECK(SplitLines(U"a\r\n") == (std::vector<std::u32string>{U"a"}));    // no empty line after a last break
    CHECK(SplitLines(U"a\r\n\r\nb") == (std::vector<std::u32string>{U"a", U"", U"b"}));
    CHECK(SplitLines(U"").empty());
    CHECK(CombineSelections({{"one", U"just this"}}) == U"just this");  // alone: as it is
    CHECK(CombineSelections({{"cmd (#1)", U"x\r\ny"}, {"wsl (#2)", U"z"}}) ==
          U"--- cmd (#1) ---\r\nx\r\ny\r\n\r\n--- wsl (#2) ---\r\nz");
    // Two selections compared: what each has that the other hasn't.
    const auto diff = DiffLines(SplitLines(U"apple\r\nbanana\r\ncherry"), SplitLines(U"apple\r\nblueberry\r\ncherry"));
    const DiffCounts counts = CountDiff(diff);
    CHECK(counts.removed == 1 && counts.added == 1 && counts.same == 2);
}

static void TestScrolledViewStays() {
    Profile p;
    p.name = "Command Prompt";
    p.commandLine = "cmd.exe";
    auto lines = [](int from, int count) {
        std::string s;
        for (int i = from; i < from + count; ++i) s += "line " + std::to_string(i) + "\r\n";
        return s;
    };
    PaneSession pane(1, p, 80, 24, 1000, std::vector<Trigger>{}, "");
    pane.FeedOutput(lines(0, 100));
    pane.FeedOutput(lines(100, 5));  // at the bottom: still there
    CHECK(pane.scrollOffset() == 0);
    pane.ScrollBy(10);
    const int64_t top = pane.ViewRows().front().line;
    pane.FeedOutput(lines(105, 7));
    CHECK(pane.ViewRows().front().line == top);
    CHECK(pane.scrollOffset() == 17);
    pane.FeedOutput("no newline yet");  // a line not finished: nothing added below
    CHECK(pane.ViewRows().front().line == top);

    // With a fold above the view, and one made below it.
    PaneSession folded(2, p, 80, 24, 1000, std::vector<Trigger>{}, "");
    auto command = [&](int from, int count) {
        folded.FeedOutput("\x1b]133;A\x07> \x1b]133;B\x07go\r\n\x1b]133;C\x07" + lines(from, count) + "\x1b]133;D;0\x07");
    };
    command(0, 40);
    CHECK(folded.ToggleLastFold());
    command(40, 60);
    folded.ScrollBy(20);
    const int64_t foldedTop = folded.ViewRows().front().line;
    command(100, 30);
    CHECK(folded.ViewRows().front().line == foldedTop);
    CHECK(folded.ToggleLastFold());  // the newest folded, below the view
    CHECK(folded.ViewRows().front().line == foldedTop);

    // The top line gone from the scrollback: the oldest kept is at the top.
    PaneSession shortPane(3, p, 80, 24, 50, std::vector<Trigger>{}, "");
    shortPane.FeedOutput(lines(0, 70));
    shortPane.ScrollToTop();
    shortPane.FeedOutput(lines(70, 30));
    CHECK(shortPane.scrollOffset() > 0);
    CHECK(shortPane.ViewRows().front().line == shortPane.terminal().firstLine());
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
    enum class Via { Ssh, Telnet };
    auto openHost = [&](Via via, const char* name) {
        // As the plugins make them.
        Profile p;
        p.name = std::string(via == Via::Ssh ? "SSH: " : "Telnet: ") + name;
        p.plugin = via == Via::Ssh ? "ssh" : "telnet";
        p.section = via == Via::Ssh ? "SSH" : "Telnet";
        p.sessionName = name;
        if (via == Via::Ssh) {
            p.kind = "ssh";
            p.commandLine = std::string("ssh.exe -p 22 -- ") + name;
        } else {
            p.type = ProfileType::Plugin;
        }
        panes.push_back(std::make_shared<PaneSession>(panes.size() + 1, p, 80, 24, 100, std::vector<Trigger>{}, ""));
        panes.back()->terminal().Feed("\x1b]0;user@box: ~\x07");
        tabs.push_back(std::make_unique<Tab>());
        tabs.back()->activePane = panes.back().get();
    };
    openHost(Via::Ssh, "Web");
    openHost(Via::Telnet, "Web");
    openHost(Via::Ssh, "Mail");
    CHECK(titles() == "Web;Web;Mail;");  // different sections, so not duplicates
    openHost(Via::Ssh, "Web");
    openHost(Via::Telnet, "Web");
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
    CHECK(s.size() == 3 && s[0].name == "Command Prompt" && s[1].name == "PowerShell" && s[2].name == "WSL");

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
    // A key given twice: the last, the one that is read. And one written with an escape.
    CHECK(SetTopLevelJson("{\"b\":1, \"b\":2, \"a\":3}", "b", Json(4)) == "{\"b\":1, \"b\":4, \"a\":3}");
    CHECK(SetTopLevelJson("{\"\\u0062\":1}", "b", Json(4)) == "{\"\\u0062\":4}");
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

// An SFTP server in memory, enough of one to test the client against.
class FakeSftpServer : public SftpTransport {
public:
    std::map<std::string, std::string> files;
    std::set<std::string> dirs = {"/", "/home", "/home/me"};
    std::set<std::string> links;
    size_t maxRead = 1 << 20;  // smaller makes the server answer reads short
    bool denyWrites = false;
    bool damage = false;
    bool closed = false;
    int reads = 0;

    bool Write(const std::string& data) override {
        if (closed) return false;
        in_ += data;
        while (in_.size() >= 4) {
            sftp::Reader h(in_.data(), 4);
            const uint32_t n = h.U32();
            if (in_.size() < 4 + n) break;
            Handle(in_.substr(4, n));
            in_.erase(0, 4 + n);
        }
        return true;
    }
    bool Read(char* data, size_t size) override {
        if (closed || out_.size() < size) return false;
        std::memcpy(data, out_.data(), size);
        out_.erase(0, size);
        return true;
    }

private:
    void Status(uint32_t id, uint32_t code) {
        out_ += sftp::Writer(sftp::kStatus).U32(id).U32(code).Str(code ? "failed" : "").Str("").Finish();
    }
    SftpAttrs AttrsOf(const std::string& path) {
        SftpAttrs a;
        a.flags = SftpAttrs::kPermissions | SftpAttrs::kSize;
        a.permissions = links.count(path) ? 0120777 : dirs.count(path) ? 040755 : 0100644;
        a.size = files.count(path) ? files.at(path).size() : 0;  // without adding the path to files
        return a;
    }
    void Handle(const std::string& body) {
        sftp::Reader r(body.data(), body.size());
        const uint8_t type = r.Byte();
        if (type == sftp::kInit) {
            out_ += sftp::Writer(sftp::kVersion).U32(3).Finish();
            return;
        }
        const uint32_t id = r.U32();
        switch (type) {
            case sftp::kRealpath: {
                std::string path = r.Str();
                if (path == ".") path = "/home/me";
                out_ += sftp::Writer(sftp::kName).U32(id).U32(1).Str(path).Str("").Attrs(SftpAttrs{}).Finish();
                return;
            }
            case sftp::kStat: {
                const std::string path = r.Str();
                if (!dirs.count(path) && !files.count(path)) return Status(id, sftp::kNoSuchFile);
                out_ += sftp::Writer(sftp::kAttrs).U32(id).Attrs(AttrsOf(path)).Finish();
                return;
            }
            case sftp::kOpendir: {
                const std::string path = r.Str();
                if (!dirs.count(path)) return Status(id, sftp::kNoSuchFile);
                std::vector<std::string> names = {".", ".."};
                for (const auto& d : dirs)
                    if (d != "/" && d != path && SftpParent(d) == path) names.push_back(d);
                for (const auto& l : links)
                    if (SftpParent(l) == path) names.push_back(l);
                for (const auto& [f, content] : files)
                    if (SftpParent(f) == path) names.push_back(f);
                const std::string handle = "d" + std::to_string(nextHandle_++);
                listings_[handle] = {path, names};
                out_ += sftp::Writer(sftp::kHandle).U32(id).Str(handle).Finish();
                return;
            }
            case sftp::kReaddir: {
                auto& [path, names] = listings_[r.Str()];
                if (names.empty()) return Status(id, sftp::kEof);
                const size_t count = std::min<size_t>(2, names.size());  // a few at a time
                sftp::Writer w(sftp::kName);
                w.U32(id).U32(static_cast<uint32_t>(count));
                for (size_t i = 0; i < count; ++i) {
                    const std::string& full = names[i];
                    const std::string name = full.substr(full.find_last_of('/') + 1);
                    w.Str(name).Str("-rw-r--r-- " + name).Attrs(AttrsOf(full));
                }
                names.erase(names.begin(), names.begin() + static_cast<std::ptrdiff_t>(count));
                out_ += w.Finish();
                return;
            }
            case sftp::kOpen: {
                const std::string path = r.Str();
                const uint32_t flags = r.U32();
                if (flags & sftp::kWriteFlag) {
                    if (denyWrites) return Status(id, sftp::kPermissionDenied);
                    if (flags & sftp::kTruncate) files[path].clear();
                } else if (!files.count(path)) {
                    return Status(id, sftp::kNoSuchFile);
                }
                const std::string handle = "f" + std::to_string(nextHandle_++);
                open_[handle] = path;
                out_ += sftp::Writer(sftp::kHandle).U32(id).Str(handle).Finish();
                return;
            }
            case sftp::kFstat:
                out_ += sftp::Writer(sftp::kAttrs).U32(id).Attrs(AttrsOf(open_[r.Str()])).Finish();
                return;
            case sftp::kRead: {
                const std::string& content = files[open_[r.Str()]];
                const uint64_t offset = r.U64();
                const uint32_t length = r.U32();
                ++reads;
                if (offset >= content.size()) return Status(id, sftp::kEof);
                const std::string data = content.substr(static_cast<size_t>(offset), std::min<size_t>(length, maxRead));
                if (damage) {  // a length that is past the end of the packet
                    out_ += sftp::Writer(sftp::kData).U32(id).U32(1000).Finish();
                    return;
                }
                out_ += sftp::Writer(sftp::kData).U32(id).Str(data).Finish();
                return;
            }
            case sftp::kWrite: {
                std::string& content = files[open_[r.Str()]];
                const uint64_t offset = r.U64();
                const std::string data = r.Str();
                if (content.size() < offset + data.size()) content.resize(static_cast<size_t>(offset + data.size()));
                content.replace(static_cast<size_t>(offset), data.size(), data);
                return Status(id, sftp::kOk);
            }
            case sftp::kClose: return Status(id, sftp::kOk);
            case sftp::kMkdir: {
                const std::string path = r.Str();
                return Status(id, !files.count(path) && dirs.insert(path).second ? sftp::kOk : sftp::kFailure);
            }
            case sftp::kRemove: return Status(id, files.erase(r.Str()) ? sftp::kOk : sftp::kNoSuchFile);
            case sftp::kRmdir: return Status(id, dirs.erase(r.Str()) ? sftp::kOk : sftp::kNoSuchFile);
            case sftp::kRename: {
                const std::string from = r.Str(), to = r.Str();
                if (!files.count(from)) return Status(id, sftp::kNoSuchFile);
                files[to] = files[from];
                files.erase(from);
                return Status(id, sftp::kOk);
            }
        }
        Status(id, sftp::kFailure);
    }

    std::string in_, out_;
    int nextHandle_ = 1;
    std::map<std::string, std::pair<std::string, std::vector<std::string>>> listings_;
    std::map<std::string, std::string> open_;
};

static std::string ReadFileBytes(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

static void TestSftp() {
    // Packets.
    SftpAttrs a;
    a.flags = SftpAttrs::kSize | SftpAttrs::kPermissions | SftpAttrs::kTimes;
    a.size = 0x123456789ull;
    a.permissions = 040755;
    a.mtime = 1700000000;
    const std::string packet = sftp::Writer(sftp::kAttrs).U32(7).Attrs(a).Finish();
    sftp::Reader r(packet.data(), packet.size());
    CHECK(r.U32() == packet.size() - 4 && r.Byte() == sftp::kAttrs && r.U32() == 7);
    const SftpAttrs back = r.Attrs();
    CHECK(r.ok() && r.left() == 0 && back.size == a.size && back.mtime == a.mtime && back.isDirectory());
    CHECK(!(r.U32() || r.ok()));  // reading past the end

    FakeSftpServer server;
    server.dirs.insert("/home/me/docs");
    server.files["/home/me/B.txt"] = "bee";
    server.files["/home/me/a.txt"] = "ay";
    std::string big;
    for (int i = 0; i < 300000; ++i) big += static_cast<char>((i * 7919) % 251);
    server.files["/home/me/big.bin"] = big;
    SftpClient client(server);
    std::string error, home;
    CHECK(client.Init(error) && client.RealPath(".", home, error) && home == "/home/me");

    std::vector<SftpEntry> list;
    CHECK(client.List(home, list, error) && list.size() == 4);
    CHECK(list.size() == 4 && list[0].name == "docs" && list[0].attrs.isDirectory() && list[1].name == "a.txt" &&
          list[2].name == "B.txt" && list[3].name == "big.bin" && list[3].attrs.size == big.size());
    CHECK(!client.List("/nowhere", list, error) && error.find("no such file") != std::string::npos);

    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "tn_sftp_test";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    // Short answers to reads, so that the rest has to be asked for.
    server.maxRead = 10000;
    int calls = 0;
    uint64_t lastDone = 0, lastTotal = 0;
    CHECK(client.Download("/home/me/big.bin", dir / "big.bin",
                          [&](uint64_t done, uint64_t total) {
                              ++calls;
                              lastDone = done;
                              lastTotal = total;
                              return true;
                          },
                          error));
    CHECK(ReadFileBytes(dir / "big.bin") == big && lastDone == big.size() && lastTotal == big.size() && calls > 10);
    CHECK(!std::filesystem::exists(dir / "big.bin.part"));

    // Cancelling leaves no file, and the connection can still be used.
    server.maxRead = 1 << 20;
    CHECK(!client.Download("/home/me/big.bin", dir / "cancelled.bin", [](uint64_t, uint64_t) { return false; }, error));
    CHECK(error == "Cancelled." && !std::filesystem::exists(dir / "cancelled.bin") &&
          !std::filesystem::exists(dir / "cancelled.bin.part"));
    CHECK(client.List(home, list, error) && list.size() == 4);
    server.damage = true;  // a damaged answer isn't the end of the file
    CHECK(!client.Download("/home/me/big.bin", dir / "damaged.bin", nullptr, error) && error.find("damaged") != std::string::npos);
    CHECK(!std::filesystem::exists(dir / "damaged.bin") && !std::filesystem::exists(dir / "damaged.bin.part"));
    server.damage = false;
    CHECK(!client.Download("/home/me/none", dir / "none", nullptr, error) && error.find("no such file") != std::string::npos);
    CHECK(!std::filesystem::exists(dir / "none"));

    // Uploads, including an empty file.
    std::string upload(100000, 'u');
    upload[99999] = 'z';
    { std::ofstream(dir / "up.bin", std::ios::binary) << upload; }
    { std::ofstream(dir / "empty.txt", std::ios::binary); }
    uint64_t upDone = 0;
    CHECK(client.Upload(dir / "up.bin", "/home/me/docs/up.bin", [&](uint64_t done, uint64_t) { upDone = done; return true; }, error));
    CHECK(server.files["/home/me/docs/up.bin"] == upload && upDone == upload.size());
    CHECK(client.Upload(dir / "empty.txt", "/home/me/empty.txt", nullptr, error) && server.files.count("/home/me/empty.txt") &&
          server.files["/home/me/empty.txt"].empty());
    server.denyWrites = true;
    CHECK(!client.Upload(dir / "up.bin", "/etc/up.bin", nullptr, error) && error.find("permission denied") != std::string::npos);
    server.denyWrites = false;
    CHECK(!client.Upload(dir / "missing", "/home/me/x", nullptr, error));

    // Whole folders, both ways.
    server.dirs.insert({"/home/me/site", "/home/me/site/css", "/home/me/site/empty"});
    server.files["/home/me/site/index.html"] = "<h1>hi</h1>";
    server.files["/home/me/site/css/a.css"] = std::string(70000, 'c');
    server.files["/home/me/site/what?.txt"] = "odd name";
    server.links.insert("/home/me/site/loop");  // would lead back up
    SftpClient::TreeCount count;
    uint64_t treeDone = 0, treeTotal = 0;
    auto watch = [&](uint64_t done, uint64_t total) {
        treeDone = done;
        treeTotal = total;
        return true;
    };
    CHECK(client.DownloadFolder("/home/me/site", dir / "site", watch, count, error));
    CHECK(count.files == 3 && count.folders == 3 && count.skipped == 1);
    CHECK(treeTotal == 70000 + 11 + 8 && treeDone == treeTotal);
    CHECK(ReadFileBytes(dir / "site" / "index.html") == "<h1>hi</h1>" &&
          ReadFileBytes(dir / "site" / "css" / "a.css").size() == 70000 &&
          ReadFileBytes(dir / "site" / "what_.txt") == "odd name" && std::filesystem::is_directory(dir / "site" / "empty"));
    CHECK(client.UploadFolder(dir / "site", "/home/me/copy", watch, count, error));
    CHECK(count.files == 3 && count.folders == 3 && count.skipped == 0 && treeDone == treeTotal);
    CHECK(server.files["/home/me/copy/css/a.css"].size() == 70000 && server.files["/home/me/copy/what_.txt"] == "odd name");
    CHECK(server.dirs.count("/home/me/copy/empty") && server.dirs.count("/home/me/copy/css"));
    // Again, over the folders that are now there.
    server.files["/home/me/copy/index.html"] = "old";
    CHECK(client.UploadFolder(dir / "site", "/home/me/copy", nullptr, count, error) &&
          server.files["/home/me/copy/index.html"] == "<h1>hi</h1>");
    // A file where a folder should go.
    server.files["/home/me/clash"] = "x";
    CHECK(!client.UploadFolder(dir / "site", "/home/me/clash", nullptr, count, error) && !error.empty());
    // Cancelling before anything is copied.
    CHECK(!client.DownloadFolder("/home/me/site", dir / "cancelled", [](uint64_t, uint64_t) { return false; }, count, error));
    CHECK(error == "Cancelled." && !std::filesystem::exists(dir / "cancelled"));
    CHECK(WindowsFileName("a:b*c.txt") == "a_b_c.txt" && WindowsFileName("dots..") == "dots__" &&
          WindowsFileName("con") == "_con" && WindowsFileName("COM3.log") == "_COM3.log" &&
          WindowsFileName("console") == "console" && WindowsFileName("") == "_");

    // What dragging out describes: each folder before what it holds, with Windows names and "\" between folders.
    std::vector<SftpEntry> site;
    CHECK(client.List("/home/me", site, error));
    site.erase(std::remove_if(site.begin(), site.end(), [](const SftpEntry& e) { return e.name != "site"; }), site.end());
    std::vector<RemoteDragItem> drag;
    int dragSkipped = 0;
    CHECK(site.size() == 1 && CollectDragItems(client, "/home/me", site, drag, dragSkipped, error));
    std::map<std::wstring, RemoteDragItem> byName;
    for (const auto& item : drag) byName[item.relative] = item;
    if (!(drag.size() == 6 && dragSkipped == 1)) {
        std::printf("  drag: %zu items, %d skipped, error '%s':", drag.size(), dragSkipped, error.c_str());
        for (const auto& item : drag) std::printf(" [%ls]", item.relative.c_str());
        std::printf("\n");
    }
    CHECK(drag.size() == 6 && dragSkipped == 1 && drag[0].relative == L"site" && drag[0].folder);
    CHECK(byName.count(L"site\\css\\a.css") && byName[L"site\\css\\a.css"].size == 70000 &&
          byName[L"site\\css\\a.css"].remote == "/home/me/site/css/a.css");
    CHECK(byName.count(L"site\\what_.txt") && byName.count(L"site\\empty") && byName[L"site\\empty"].folder);
    CHECK(!CollectDragItems(client, "/home/me", site, drag, dragSkipped, error, 3) && error.find("Download") != std::string::npos);

    // Folders and names.
    CHECK(client.MakeFolder("/home/me/new", error) && server.dirs.count("/home/me/new"));
    CHECK(client.Rename("/home/me/a.txt", "/home/me/c.txt", error) && server.files.count("/home/me/c.txt"));
    CHECK(client.RemoveFile("/home/me/c.txt", error) && !server.files.count("/home/me/c.txt"));
    CHECK(!client.RemoveFile("/home/me/c.txt", error));
    CHECK(client.RemoveFolder("/home/me/new", error));
    SftpAttrs st;
    CHECK(client.Stat("/home/me/docs", st, error) && st.isDirectory());

    // A connection that has gone stays gone.
    server.closed = true;
    CHECK(!client.List(home, list, error) && error == "The connection closed.");
    server.closed = false;
    CHECK(!client.List(home, list, error) && error == "The connection closed.");
    std::filesystem::remove_all(dir);

    CHECK(SftpJoin("/home/me", "a") == "/home/me/a" && SftpJoin("/", "etc") == "/etc");
    CHECK(SftpParent("/home/me/a") == "/home/me" && SftpParent("/home") == "/" && SftpParent("/") == "/" &&
          SftpParent("/home/me/") == "/home");

    const std::string opts = " -s -T -o ClearAllForwardings=yes -o ConnectTimeout=20 -o ServerAliveInterval=15"
                             " -o RemoteCommand=none -o RequestTTY=no";
    CHECK(SftpCommandLine("ssh.exe -p 2222 -l me -- web") == "ssh.exe" + opts + " -p 2222 -l me -- web sftp");
    CHECK(SftpCommandLine("ssh.exe box") == "ssh.exe" + opts + " box sftp");
    CHECK(SftpCommandLine("\"C:\\Program Files\\OpenSSH\\ssh.exe\" -i \"C:\\my keys\\id\" me@box") ==
          "\"C:\\Program Files\\OpenSSH\\ssh.exe\"" + opts + " -i \"C:\\my keys\\id\" me@box sftp");
    CHECK(SftpCommandLine("ssh.exe -A -p 22 box") == "ssh.exe" + opts + " -A -p 22 box sftp");
    CHECK(SftpCommandLine("ssh.exe box -t tmux").empty());  // runs a command of its own
    CHECK(SftpCommandLine("ssh.exe -p 22").empty());
    CHECK(SftpCommandLine("cmd.exe /c ssh box").empty());

    CHECK(RemoteFolderFromTerminal("/srv/my%20site", "me@web: ~", "/home/me") == "/srv/my site");  // OSC 7 wins
    CHECK(RemoteFolderFromTerminal("", "me@web: ~/src/app", "/home/me") == "/home/me/src/app");
    CHECK(RemoteFolderFromTerminal("", "me@web: ~", "/home/me") == "/home/me");
    CHECK(RemoteFolderFromTerminal("", "root@web:/etc/nginx", "/root") == "/etc/nginx");
    CHECK(RemoteFolderFromTerminal("", "me@web: ~", "").empty());
    for (const char* title : {"", "vim notes.txt", "Windows PowerShell", "a b@c: /x", "me@web: top"})
        CHECK(RemoteFolderFromTerminal("", title, "/home/me").empty());
}

#ifdef _WIN32
// Against a real server, when TN_SFTP_TEST holds an ssh command line for one, such as
// "ssh.exe -i key -p 22022 -l me 127.0.0.1". Skipped otherwise.
static void TestSftpLive() {
    char* raw = nullptr;
    size_t rawSize = 0;
    if (_dupenv_s(&raw, &rawSize, "TN_SFTP_TEST") != 0 || !raw) return;
    const std::string ssh = raw;
    std::free(raw);
    if (ssh.empty()) return;
    std::printf("SFTP against %s\n", ssh.c_str());
    auto finishAll = [](SftpConnection& c, int& pending) {
        for (int i = 0; i < 600 && pending > 0; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            c.Poll();
        }
    };
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "tn_sftp_live";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    std::string big;
    for (int i = 0; i < 5000000; ++i) big += static_cast<char>((i * 31) % 253);
    { std::ofstream(dir / "big.bin", std::ios::binary) << big; }
    {
        SftpConnection c(SftpCommandLine(ssh), nullptr);
        int pending = 0;
        auto queue = [&](SftpConnection::Job job, std::function<void(bool, const std::string&)> check) {
            ++pending;
            c.Queue(std::move(job), [&pending, check](bool ok, const std::string& error) {
                --pending;
                check(ok, error);
            });
        };
        std::vector<SftpEntry> list;
        queue([&](SftpClient& client, std::string& error) { return client.List(".", list, error); },
              [](bool ok, const std::string& error) { CHECK(ok); if (!ok) std::printf("  list: %s\n", error.c_str()); });
        queue([&](SftpClient& client, std::string& error) {
                  return client.MakeFolder("tn-live", error) &&
                         client.Upload(dir / "big.bin", "tn-live/big.bin", nullptr, error) &&
                         client.Download("tn-live/big.bin", dir / "back.bin", nullptr, error) &&
                         client.RemoveFile("tn-live/big.bin", error) && client.RemoveFolder("tn-live", error);
              },
              [](bool ok, const std::string& error) { CHECK(ok); if (!ok) std::printf("  round trip: %s\n", error.c_str()); });
        // A folder there and back, with a folder inside and an empty one.
        std::filesystem::create_directories(dir / "tree" / "inner");
        std::filesystem::create_directories(dir / "tree" / "empty");
        { std::ofstream(dir / "tree" / "top.txt", std::ios::binary) << "top"; }
        { std::ofstream(dir / "tree" / "inner" / "deep.bin", std::ios::binary) << big.substr(0, 200000); }
        SftpClient::TreeCount up, down;
        queue([&](SftpClient& client, std::string& error) {
                  std::string ignored;
                  const bool ok = client.UploadFolder(dir / "tree", "tn-live-tree", nullptr, up, error) &&
                                  client.DownloadFolder("tn-live-tree", dir / "back", nullptr, down, error);
                  for (const char* f : {"tn-live-tree/top.txt", "tn-live-tree/inner/deep.bin"}) client.RemoveFile(f, ignored);
                  for (const char* d : {"tn-live-tree/inner", "tn-live-tree/empty", "tn-live-tree"}) client.RemoveFolder(d, ignored);
                  return ok;
              },
              [](bool ok, const std::string& error) { CHECK(ok); if (!ok) std::printf("  folders: %s\n", error.c_str()); });
        const auto start = std::chrono::steady_clock::now();
        finishAll(c, pending);
        CHECK(up.files == 2 && up.folders == 3 && down.files == 2 && down.folders == 3);
        CHECK(ReadFileBytes(dir / "back" / "top.txt") == "top" &&
              ReadFileBytes(dir / "back" / "inner" / "deep.bin") == big.substr(0, 200000) &&
              std::filesystem::is_directory(dir / "back" / "empty"));
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
        CHECK(pending == 0 && c.connected() && !c.home().empty());
        CHECK(ReadFileBytes(dir / "back.bin") == big);
        std::printf("  home %s, %zu entries, 5 MB up and down in %lld ms\n", c.home().c_str(), list.size(),
                    static_cast<long long>(ms));
    }
    {
        // Dragging out of the sidebar: the shell's own drop target for a folder, which is what Explorer uses when
        // something is dropped on it, copies the virtual files.
        OleInitialize(nullptr);
        SftpConnection c(SftpCommandLine(ssh), nullptr);
        std::string error;
        SftpClient::TreeCount up;
        if (!c.RunAndWait([&](SftpClient& client, std::string& e) { return client.UploadFolder(dir / "tree", "tn-live-drag", nullptr, up, e); },
                          error, 60000)) {
            CHECK(!"upload for the drag");
            std::printf("  %s\n", error.c_str());
        }
        std::vector<SftpEntry> home;
        std::vector<RemoteDragItem> items;
        int skipped = 0;
        CHECK(c.RunAndWait([&](SftpClient& client, std::string& e) {
                  if (!client.List(".", home, e)) return false;
                  home.erase(std::remove_if(home.begin(), home.end(), [](const SftpEntry& x) { return x.name != "tn-live-drag"; }),
                             home.end());
                  return CollectDragItems(client, ".", home, items, skipped, e);
              },
              error, 60000));
        if (!error.empty()) std::printf("  collecting: %s\n", error.c_str());
        CHECK(items.size() == 5);  // the folder, inner, empty, top.txt and inner\deep.bin
        int fetched = 0;
        IDataObject* data = CreateRemoteDataObject(
            items,
            [&](const std::string& remote, const std::filesystem::path& local, std::string& e) {
                ++fetched;
                return c.RunAndWait([&](SftpClient& client, std::string& e2) { return client.Download(remote, local, nullptr, e2); },
                                    e, 60000);
            },
            dir / "dragtemp");
        CHECK(data != nullptr);
        const std::filesystem::path dropped = dir / "dropped";
        std::filesystem::create_directories(dropped);
        PIDLIST_ABSOLUTE pidl = nullptr;
        IShellFolder* parent = nullptr;
        PCUITEMID_CHILD child = nullptr;
        IDropTarget* target = nullptr;
        if (data && SUCCEEDED(SHParseDisplayName(dropped.c_str(), nullptr, &pidl, 0, nullptr)) &&
            SUCCEEDED(SHBindToParent(pidl, IID_PPV_ARGS(&parent), &child)) &&
            SUCCEEDED(parent->GetUIObjectOf(nullptr, 1, &child, IID_IDropTarget, nullptr, reinterpret_cast<void**>(&target)))) {
            DWORD effect = DROPEFFECT_COPY;
            POINTL at{0, 0};
            CHECK(SUCCEEDED(target->DragEnter(data, MK_LBUTTON, at, &effect)) && (effect & DROPEFFECT_COPY));
            CHECK(fetched == 0);  // nothing is downloaded by just passing over
            effect = DROPEFFECT_COPY;
            CHECK(SUCCEEDED(target->Drop(data, MK_LBUTTON, at, &effect)));
            target->Release();
        } else {
            CHECK(!"no drop target");
        }
        if (parent) parent->Release();
        CoTaskMemFree(pidl);
        if (data) data->Release();
        CHECK(fetched == 2);
        CHECK(ReadFileBytes(dropped / "tn-live-drag" / "top.txt") == "top" &&
              ReadFileBytes(dropped / "tn-live-drag" / "inner" / "deep.bin") == big.substr(0, 200000) &&
              std::filesystem::is_directory(dropped / "tn-live-drag" / "empty"));
        CHECK(!std::filesystem::exists(dir / "dragtemp"));  // cleaned up with the data object
        std::printf("  dragged out: %zu items, %d files downloaded on drop\n", items.size(), fetched);
        c.RunAndWait([](SftpClient& client, std::string& e) {
            std::string ignored;
            for (const char* f : {"tn-live-drag/top.txt", "tn-live-drag/inner/deep.bin"}) client.RemoveFile(f, ignored);
            for (const char* d : {"tn-live-drag/inner", "tn-live-drag/empty", "tn-live-drag"}) client.RemoveFolder(d, e);
            return true;
        },
                     error, 30000);
        OleUninitialize();
    }
    {
        // A refused login says why.
        std::string refused = ssh;
        refused.replace(refused.find(" -l ") + 4, refused.find(' ', refused.find(" -l ") + 4) - refused.find(" -l ") - 4,
                        "nobody");
        SftpConnection c(SftpCommandLine(refused), nullptr);
        int pending = 1;
        std::string why;
        c.Queue([](SftpClient&, std::string&) { return true; }, [&](bool ok, const std::string& error) {
            --pending;
            CHECK(!ok);
            why = error;
        });
        finishAll(c, pending);
        std::printf("  refused: %s\n", why.c_str());
        CHECK(why.find("refused the login") != std::string::npos && !c.connected());
    }
    std::filesystem::remove_all(dir);
}
#endif

static void TestTftpProtocol() {
    // A drive's root as the folder ("D:\\", kept whole by the window): files in it, and nothing above it.
    {
        std::filesystem::path out;
        std::string why;
        CHECK(tftp::ResolvePath(L"C:\\", "boot/x.bin", out, why) && out == std::filesystem::path(L"C:\\boot\\x.bin"));
        CHECK(!tftp::ResolvePath(L"C:\\", "../x.bin", out, why));
    }
    // The firewall rule: UDP on the server's port only, for this program only, on private and work networks.
    CHECK(tftp::FirewallRuleName(69) == L"Termi-nous TFTP server (UDP 69)");
    CHECK(tftp::FirewallAddArguments(6969, L"C:\\Program Files\\Termi-nous\\Termi-nous.exe") ==
          L"advfirewall firewall add rule name=\"Termi-nous TFTP server (UDP 6969)\" dir=in action=allow protocol=UDP "
          L"localport=6969 profile=private,domain enable=yes program=\"C:\\Program Files\\Termi-nous\\Termi-nous.exe\"");
    CHECK(tftp::FirewallDeleteArguments(tftp::kOldFirewallRule) ==
          L"advfirewall firewall delete rule name=\"Termi-nous TFTP server\"");
    tftp::Request r;
    r.op = tftp::kRrq;
    r.file = "configs/switch1.cfg";
    r.mode = "octet";
    r.options = {{"blksize", "1428"}, {"tsize", "0"}, {"windowsize", "200"}, {"timeout", "0"}, {"multicast", ""}};
    const std::string wire = tftp::MakeRequest(r);
    tftp::Request back;
    CHECK(tftp::ParseRequest(wire.data(), wire.size(), back) && back.file == r.file && back.mode == "octet" &&
          back.options.size() == 5);
    std::string upper = wire;
    upper.replace(upper.find("octet"), 5, "OCTET");
    CHECK(tftp::ParseRequest(upper.data(), upper.size(), back) && back.mode == "octet");
    CHECK(!tftp::ParseRequest(wire.data(), 3, back));
    const std::string ack = tftp::MakeAck(7);
    CHECK(!tftp::ParseRequest(ack.data(), ack.size(), back) && tftp::OpcodeOf(ack.data(), ack.size()) == tftp::kAck &&
          tftp::Block(ack.data(), ack.size()) == 7);
    const std::string err = tftp::MakeError(tftp::kNotFound, "File not found");
    CHECK(tftp::ErrorMessage(err.data(), err.size()) == "File not found");

    // Options: within limits, timeout 0 is refused, and unknown ones are left out of the reply.
    tftp::Agreed a = tftp::Negotiate(r, 5000);
    CHECK(a.blockSize == 1428 && a.window == 64 && a.timeoutSeconds == 3 && a.sizeKnown && a.size == 5000);
    CHECK(a.reply.size() == 3 && a.reply[1].second == "5000" && a.reply[2].second == "64");
    r.options = {{"blksize", "4"}, {"blksize", "99999"}};
    a = tftp::Negotiate(r, 0);
    CHECK(a.blockSize == 65464 && a.reply.size() == 1);
    r.op = tftp::kWrq;
    r.options = {{"tsize", "123456"}};
    a = tftp::Negotiate(r, 0);
    CHECK(a.sizeKnown && a.size == 123456 && a.reply[0].second == "123456");
    r.options = {};
    CHECK(tftp::Negotiate(r, 0).reply.empty());

    CHECK(tftp::ToNetascii("a\nb\r\nc\rd") == std::string("a\r\nb\r\nc\r\0d", 10));
    CHECK(tftp::FromNetascii(std::string("a\r\nb\r\0c", 7)) == "a\r\nb\rc");

    const std::filesystem::path root = std::filesystem::temp_directory_path() / "tn_tftp_paths";
    std::filesystem::create_directories(root / "sub");
    std::filesystem::path p;
    std::string why;
    CHECK(tftp::ResolvePath(root, "/sub/fw.bin", p, why) && p == root / "sub" / "fw.bin");
    CHECK(tftp::ResolvePath(root, "sub\\fw.bin", p, why) && p == root / "sub" / "fw.bin");
    CHECK(tftp::ResolvePath(root, "new.cfg", p, why) && p == root / "new.cfg");
    for (const char* bad : {"../secret", "sub/../../x", "c:/windows/win.ini", "C:\\x", "file.txt:stream", "con",
                            "a?b", "/", "", "trailing."})
        CHECK(!tftp::ResolvePath(root, bad, p, why) && !why.empty());
    std::filesystem::remove_all(root);
}

#ifdef _WIN32
// A small TFTP client over loopback, which can also misbehave on purpose.
struct TftpTestClient {
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    sockaddr_in server{};
    bool learned = false;  // the transfer's own port
    TftpTestClient(int port) {
        sockaddr_in local{};
        local.sin_family = AF_INET;
        inet_pton(AF_INET, "127.0.0.1", &local.sin_addr);
        bind(s, reinterpret_cast<sockaddr*>(&local), sizeof(local));
        server.sin_family = AF_INET;
        server.sin_port = htons(static_cast<u_short>(port));
        inet_pton(AF_INET, "127.0.0.1", &server.sin_addr);
        DWORD ms = 3000;
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&ms), sizeof(ms));
    }
    ~TftpTestClient() { closesocket(s); }
    void Send(const std::string& p) {
        sendto(s, p.data(), static_cast<int>(p.size()), 0, reinterpret_cast<sockaddr*>(&server), sizeof(server));
    }
    std::string Receive() {
        char buf[70000];
        sockaddr_in from{};
        int len = sizeof(from);
        const int n = recvfrom(s, buf, sizeof(buf), 0, reinterpret_cast<sockaddr*>(&from), &len);
        if (n <= 0) return {};
        if (!learned) server.sin_port = from.sin_port, learned = true;
        return std::string(buf, static_cast<size_t>(n));
    }
    // A whole download; options as given. Returns the file, or "" with `error` set.
    std::string Get(const std::string& file, std::vector<std::pair<std::string, std::string>> options, std::string& error,
                    uint32_t block = 512, std::vector<std::pair<std::string, std::string>>* oack = nullptr,
                    const std::string& mode = "octet") {
        tftp::Request r;
        r.op = tftp::kRrq;
        r.file = file;
        r.mode = mode;
        r.options = std::move(options);
        Send(tftp::MakeRequest(r));
        std::string out;
        uint16_t expected = 1;
        for (;;) {
            const std::string p = Receive();
            if (p.empty()) {
                error = "timed out";
                return {};
            }
            const uint16_t op = tftp::OpcodeOf(p.data(), p.size());
            if (op == tftp::kError) {
                error = tftp::ErrorMessage(p.data(), p.size()) + " (" + std::to_string(tftp::Block(p.data(), p.size())) + ")";
                return {};
            }
            if (op == tftp::kOack) {
                if (oack) {
                    std::vector<std::string> fields;
                    size_t start = 2;
                    for (size_t i = 2; i < p.size(); ++i)
                        if (p[i] == '\0') fields.emplace_back(p.data() + start, i - start), start = i + 1;
                    for (size_t i = 0; i + 1 < fields.size(); i += 2) oack->push_back({fields[i], fields[i + 1]});
                }
                Send(tftp::MakeAck(0));
                continue;
            }
            if (op != tftp::kData) continue;
            if (tftp::Block(p.data(), p.size()) != expected) continue;
            out.append(p.data() + 4, p.size() - 4);
            Send(tftp::MakeAck(expected));
            ++expected;
            if (p.size() - 4 < block) return out;
        }
    }
    bool Put(const std::string& file, const std::string& content, std::string& error) {
        tftp::Request r;
        r.op = tftp::kWrq;
        r.file = file;
        r.mode = "octet";
        Send(tftp::MakeRequest(r));
        uint16_t block = 0;
        size_t offset = 0;
        for (;;) {
            const std::string p = Receive();
            if (p.empty()) {
                error = "timed out";
                return false;
            }
            const uint16_t op = tftp::OpcodeOf(p.data(), p.size());
            if (op == tftp::kError) {
                error = tftp::ErrorMessage(p.data(), p.size()) + " (" + std::to_string(tftp::Block(p.data(), p.size())) + ")";
                return false;
            }
            if (op != tftp::kAck || tftp::Block(p.data(), p.size()) != block) continue;
            if (block > 0 && (offset == content.size() + 1)) return true;  // the short last block was acknowledged
            const size_t len = std::min<size_t>(512, content.size() - std::min(offset, content.size()));
            ++block;
            Send(tftp::MakeData(block, content.data() + std::min(offset, content.size()), len));
            offset = len < 512 ? content.size() + 1 : offset + len;
        }
    }
};

// Everything's reply to a query, read by ParseEverythingReply: names and folders as sent, and replies that lie about
// their counts or offsets read only what came.
static void TestEverythingReply() {
    using tn::everything::ParseEverythingReply;
    auto dword = [](std::string& s, uint32_t v) { s.append(reinterpret_cast<const char*>(&v), sizeof(v)); };
    auto wide = [](std::string& s, const std::wstring& w) {
        s.append(reinterpret_cast<const char*>(w.c_str()), (w.size() + 1) * sizeof(wchar_t));
    };
    // Header (7 DWORDs), two items (flags, name offset, path offset), then the names. A stray byte after the first
    // name puts the second item's names at odd offsets: nothing says they must be aligned.
    std::string reply;
    for (uint32_t v : {1u, 1u, 2u, 1u, 1u, 2u, 0u}) dword(reply, v);
    const uint32_t a = 28 + 24, b = a + 20 + 1, c = b + 8, d = c + 18;
    dword(reply, 0), dword(reply, a), dword(reply, b);
    dword(reply, 1), dword(reply, c), dword(reply, d);
    wide(reply, L"notes.txt");  // 20 bytes, at a
    reply.push_back('\x7f');    // the stray byte
    wide(reply, L"C:\\");       // 8 bytes, at b
    wide(reply, L"Projects");   // 18 bytes, at c
    wide(reply, L"D:\\x");      // 10 bytes, at d
    std::vector<tn::filesearch::Hit> hits;
    CHECK(ParseEverythingReply(reply.data(), reply.size(), hits) && hits.size() == 2);
    if (hits.size() == 2) {
        CHECK(hits[0].name == L"notes.txt" && hits[0].folder == L"C:\\" && !hits[0].isFolder);
        CHECK(hits[1].name == L"Projects" && hits[1].folder == L"D:\\x" && hits[1].isFolder);
    }

    // Shorter than a header: not a reply.
    hits.clear();
    CHECK(!ParseEverythingReply(reply.data(), 27, hits) && hits.empty());
    // A count of 4 billion items, with room for one: one read.
    std::string lying = reply.substr(0, 28 + 12);
    const uint32_t huge = 0xFFFFFFFFu;
    std::memcpy(&lying[20], &huge, 4);
    hits.clear();
    CHECK(ParseEverythingReply(lying.data(), lying.size(), hits) && hits.size() == 1);
    // Offsets past the end, and a name with no NUL before the end: empty, and cut at the end.
    std::string past = reply;
    const uint32_t beyond = 0x7FFFFFF0u, last = static_cast<uint32_t>(past.size() - 2);
    std::memcpy(&past[28 + 4], &beyond, 4);
    std::memcpy(&past[28 + 8], &last, 4);
    past.back() = 'Z', past[past.size() - 2] = 'Y';  // the last wchar_t isn't NUL any more
    hits.clear();
    CHECK(ParseEverythingReply(past.data(), past.size(), hits) && hits.size() == 2 && hits[0].name.empty() &&
          hits[0].folder.size() == 1);
}

static void TestTftpServer() {
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "tn_tftp_server";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root / "sub");
    std::string fw;
    for (int i = 0; i < 300000; ++i) fw += static_cast<char>((i * 131) % 256);
    { std::ofstream(root / "sub" / "fw.bin", std::ios::binary) << fw; }
    { std::ofstream(root / "exact.bin", std::ios::binary) << std::string(1024, 'x'); }
    { std::ofstream(root / "notes.txt", std::ios::binary) << "one\ntwo\n"; }
    { std::ofstream(std::filesystem::temp_directory_path() / "tn_tftp_secret.txt") << "secret"; }

    int wakes = 0;
    TftpServer server([&] { ++wakes; });
    TftpSettings settings;
    settings.folder = root.wstring();
    settings.address = "127.0.0.1";  // loopback only, so that Windows Firewall has nothing to ask
    settings.port = 0;               // any free port
    settings.allowUploads = true;
    std::string error;
    CHECK(server.Start(settings, error) && server.running() && server.port() > 0);
    const int port = server.port();

    {
        TftpTestClient c(port);
        c.Send(std::string(20000, 'x'));  // too big to be a request: the server goes on (the next one is answered)
    }
    {
        TftpTestClient c(port);
        CHECK(c.Get("/sub/fw.bin", {}, error) == fw);  // plain, 512 bytes at a time
    }
    {
        TftpTestClient c(port);
        std::vector<std::pair<std::string, std::string>> oack;
        CHECK(c.Get("sub\\fw.bin", {{"blksize", "1428"}, {"tsize", "0"}, {"windowsize", "8"}}, error, 1428, &oack) == fw);
        CHECK(oack.size() == 3 && oack[1].first == "tsize" && oack[1].second == std::to_string(fw.size()));
    }
    {
        TftpTestClient c(port);
        CHECK(c.Get("exact.bin", {}, error) == std::string(1024, 'x'));  // ends with an empty block
    }
    {
        TftpTestClient c(port);
        CHECK(c.Get("notes.txt", {}, error, 512, nullptr, "netascii") == "one\r\ntwo\r\n");
    }
    for (const char* bad : {"../tn_tftp_secret.txt", "missing.bin"}) {
        TftpTestClient c(port);
        CHECK(c.Get(bad, {}, error).empty() && !error.empty());
    }

    // Uploads: in place only once complete, not over an existing file unless allowed.
    std::string upload(2000, 'u');
    {
        TftpTestClient c(port);
        CHECK(c.Put("backup.cfg", upload, error));
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    CHECK(ReadFileBytes(root / "backup.cfg") == upload);
    {
        TftpTestClient c(port);
        CHECK(!c.Put("backup.cfg", "new", error) && error.find("(6)") != std::string::npos);
        CHECK(ReadFileBytes(root / "backup.cfg") == upload);
    }

    // A device that misses a block: the server sends it again once the agreed second has passed.
    {
        TftpTestClient c(port);
        tftp::Request r;
        r.op = tftp::kRrq;
        r.file = "notes.txt";
        r.mode = "octet";
        r.options = {{"timeout", "1"}};
        c.Send(tftp::MakeRequest(r));
        CHECK(tftp::OpcodeOf(c.Receive().data(), 2) == tftp::kOack);
        c.Send(tftp::MakeAck(0));
        const std::string first = c.Receive();  // not acknowledged
        const auto before = std::chrono::steady_clock::now();
        const std::string again = c.Receive();
        const auto waited = std::chrono::steady_clock::now() - before;
        CHECK(!first.empty() && again == first && waited > std::chrono::milliseconds(700));
        c.Send(tftp::MakeAck(1));
    }

    server.Stop();
    CHECK(!server.running());
    settings.allowUploads = false;
    settings.allowOverwrite = true;
    CHECK(server.Start(settings, error));
    {
        TftpTestClient c(server.port());
        CHECK(!c.Put("other.cfg", "x", error) && error.find("(2)") != std::string::npos);
    }
    // The same port twice: the second says so.
    {
        TftpServer second(nullptr);
        TftpSettings same = settings;
        same.port = server.port();
        CHECK(!second.Start(same, error) && error.find("already in use") != std::string::npos);
    }
    // The device hears of the refusal a moment before the transfer is marked as failed.
    auto transfers = server.Transfers();
    for (int i = 0; i < 50 && !transfers.empty() && transfers.back().state == TftpTransfer::Running; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        transfers = server.Transfers();
    }
    CHECK(!transfers.empty() && transfers.back().upload && transfers.back().state == TftpTransfer::Failed);
    server.Stop();
    CHECK(wakes > 0);
    const std::filesystem::path missing = root / "nope";
    settings.folder = missing.wstring();
    CHECK(!server.Start(settings, error) && error.find("folder") != std::string::npos);

    // An independent client, when asked for: curl, as shipped with Windows.
    char* raw = nullptr;
    size_t rawSize = 0;
    if (_dupenv_s(&raw, &rawSize, "TN_TFTP_CURL") == 0 && raw) {
        std::free(raw);
        settings.folder = root.wstring();
        settings.allowUploads = true;
        CHECK(server.Start(settings, error));
        const std::string url = "tftp://127.0.0.1:" + std::to_string(server.port()) + "/";
        const std::string out = (root / "curl.out").string();
        auto run = [](const std::string& cmd) { return std::system(("\"" + cmd + "\"").c_str()); };
        const std::string curl = "C:\\Windows\\System32\\curl.exe -s -S --max-time 30 ";
        CHECK(run(curl + url + "sub/fw.bin -o " + out) == 0 && ReadFileBytes(out) == fw);
        CHECK(run(curl + "--tftp-blksize 1428 " + url + "sub/fw.bin -o " + out) == 0 && ReadFileBytes(out) == fw);
        CHECK(run(curl + "--tftp-no-options " + url + "exact.bin -o " + out) == 0 && ReadFileBytes(out) == std::string(1024, 'x'));
        CHECK(run(curl + "-T " + (root / "sub" / "fw.bin").string() + " " + url + "uploaded.bin") == 0);
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        CHECK(ReadFileBytes(root / "uploaded.bin") == fw);
        CHECK(run(curl + url + "../tn_tftp_secret.txt -o " + out + " 2>nul") != 0);
        server.Stop();
        std::printf("TFTP checked with curl\n");
    }
    std::filesystem::remove_all(root);
    std::filesystem::remove(std::filesystem::temp_directory_path() / "tn_tftp_secret.txt");
}
#endif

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

    // Which PowerShell runs as administrator: only the known places, and only a single folder's name in them.
    std::string where, name;
    CHECK(ParseElevatedTarget("pf:7", where, name) && where == "pf" && name == "7");
    CHECK(ParseElevatedTarget("pf86:7-preview", where, name) && where == "pf86" && name == "7-preview");
    CHECK(ParseElevatedTarget("store:Microsoft.PowerShell_7.7.0.0_x64__8wekyb3d8bbwe", where, name) &&
          where == "store" && name == "Microsoft.PowerShell_7.7.0.0_x64__8wekyb3d8bbwe");
    CHECK(ParseElevatedTarget("store:Microsoft.PowerShellPreview_7.6.0.0_x64__8wekyb3d8bbwe", where, name));
    CHECK(ParseElevatedTarget("dotnet", where, name) && where == "dotnet");
    CHECK(ParseElevatedTarget("scoop:pwsh-preview", where, name) && name == "pwsh-preview");
    for (const char* bad : {"", "pf:", "pf:..", "pf:.", "pf:7\\..\\..\\Windows", "pf:7/x", "pf:a b", "pf:C:",
                            "store:Contoso.Evil_1.0", "store:..", "dotnet:x", "scoop:git", "scoop:", "other:7",
                            "pf:7 --elevated-host"})
        CHECK(!ParseElevatedTarget(bad, where, name));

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
    const std::vector<Host> hosts = {web};

    Tunnel t;
    t.name = "Database";
    t.host = "Web";
    t.listenPort = 15432;
    t.targetHost = "db";
    t.targetPort = 5432;
    CHECK(ValidateTunnel(t, hosts).empty());
    const std::string common =
        "ssh.exe -N -T -v -o ExitOnForwardFailure=yes -o ServerAliveInterval=15 "
        "-o ServerAliveCountMax=3 -o ConnectTimeout=20 -p 2222 -l me -o RemoteCommand=none -o ForwardAgent=no ";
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
    std::vector<std::string> warnings;
    SshSettings s = LoadSshSettings(root["hosts"], root["tunnels"], &warnings);
    CHECK(s.tunnels.size() == 3 && warnings.size() == 3);
    CHECK(s.tunnels[0].autoStart && s.tunnels[0].type == TunnelType::Local && s.tunnels[0].targetPort == 5432);
    CHECK(s.tunnels[1].type == TunnelType::Dynamic && !s.tunnels[1].autoStart);
    CHECK(s.tunnels[2].type == TunnelType::Remote && s.tunnels[2].targetHost == "localhost");
    Json arr = Json::MakeArray(), hostArr = Json::MakeArray();
    for (const auto& tunnel : s.tunnels) arr.push(TunnelToJson(tunnel));
    for (const auto& host : s.hosts) hostArr.push(HostToJson(host));
    CHECK(LoadSshSettings(hostArr, arr, nullptr).tunnels == s.tunnels);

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

static void TestAccessibility() {
    // Accessible window names and privacy masking.
    CHECK(BuildAccessibleWindowName("cmd.exe", "Command Prompt", "C:\\work", false, false, false) ==
          "Termi-nous - cmd.exe, Command Prompt (C:\\work)");
    CHECK(BuildAccessibleWindowName("PowerShell", "PowerShell", "C:\\secret\\dir", true, true, true) ==
          "Termi-nous - PowerShell [Admin] [Recording] [Privacy]");
    CHECK(BuildAccessibleWindowName("", "SSH", "", false, false, false) == "Termi-nous - SSH");

    // Overlay navigation announcements.
    CHECK(BuildOverlayAnnouncement("Command Palette", "Settings...", 0, 42) == "Command Palette: Settings..., 1 of 42");
    CHECK(BuildOverlayAnnouncement("Find", "", 0, 0) == "Find");

    // Terminal text snapshot: scrollback tail, visible viewport offsets, and cursor offset.
    {
        Terminal term(40, 4, 100);
        term.Feed("line1\r\nline2\r\nline3\r\nline4\r\nline5\r\nprompt> hi");
        const AccessibleSnapshot snap = BuildTerminalSnapshot(term, 10);
        CHECK(snap.text.find(L"line1") != std::wstring::npos);
        CHECK(snap.text.find(L"prompt> hi") != std::wstring::npos);
        CHECK(snap.visibleStart > 0 && snap.visibleEnd == static_cast<int>(snap.text.size()));
        const std::wstring visible = snap.text.substr(static_cast<size_t>(snap.visibleStart));
        CHECK(visible.find(L"line1") == std::wstring::npos && visible.find(L"prompt> hi") != std::wstring::npos);
        CHECK(snap.cursorOffset == static_cast<int>(snap.text.size()));

        // Bounded scrollback tail.
        const AccessibleSnapshot capped = BuildTerminalSnapshot(term, 1);
        CHECK(capped.text.find(L"line1") == std::wstring::npos && capped.text.find(L"line2") != std::wstring::npos);
    }

    // Text-range expansion and cursor movement across Character, Word, Line, Document.
    {
        const std::wstring sample = L"hello world\nsecond_line here\nthird";
        int s = 1, e = 1;
        ExpandAccessibleRange(sample, s, e, AccessibleTextUnit::Word);
        CHECK(sample.substr(static_cast<size_t>(s), static_cast<size_t>(e - s)) == L"hello");
        s = 14;
        e = 14;
        ExpandAccessibleRange(sample, s, e, AccessibleTextUnit::Line);
        CHECK(sample.substr(static_cast<size_t>(s), static_cast<size_t>(e - s)) == L"second_line here\n");
        ExpandAccessibleRange(sample, s, e, AccessibleTextUnit::Document);
        CHECK(s == 0 && e == static_cast<int>(sample.size()));

        CHECK(MoveAccessibleOffset(sample, 0, AccessibleTextUnit::Character, 3) == 3);
        CHECK(MoveAccessibleOffset(sample, 0, AccessibleTextUnit::Word, 1) == 6);  // "world"
        CHECK(MoveAccessibleOffset(sample, 0, AccessibleTextUnit::Line, 1) == 12);  // "second_line"
        CHECK(MoveAccessibleOffset(sample, 12, AccessibleTextUnit::Line, -1) == 0);
        CHECK(MoveAccessibleOffset(sample, 5, AccessibleTextUnit::Document, 1) == static_cast<int>(sample.size()));
    }
}

static void TestIconPacks() {
    const auto builtins = BuiltinIconPacks();
    CHECK(builtins.size() == 4 && builtins[0].name == "none" && builtins[1].name == "minimal" &&
          builtins[2].name == "emoji" && builtins[3].name == "nerd");

    const IconPack& none = ActiveIconPack("none", builtins);
    const IconPack& minimal = ActiveIconPack("MINIMAL", builtins);
    const IconPack& emoji = ActiveIconPack("emoji", builtins);
    CHECK(SectionIcon(none, "PowerShell").empty());
    CHECK(ProfileIcon(none, "PowerShell", "PowerShell", "local", "X").empty());
    CHECK(!SectionIcon(minimal, "PowerShell").empty() && !SectionIcon(minimal, "SSH").empty());
    CHECK(!SectionIcon(emoji, "WSL").empty() && !IconPackPreview(emoji).empty());
    CHECK(ActiveIconPack("does-not-exist", builtins).name == "none");

    // Custom pack parsing, round-trip, merging, and resolution priority.
    Json doc;
    CHECK(Json::Parse(R"({
        "iconPack": "Ops",
        "iconPacks": [
            {
                "name": "Ops",
                "description": "Team icons",
                "sections": {"SSH": "[SSH]"},
                "kinds": {"local": "[LOC]"},
                "profiles": {"Prod DB": "[DB]"},
                "fallback": "[*]"
            }
        ]
    })", doc));
    const Settings cfg = ParseSettings(doc);
    CHECK(cfg.iconPack == "Ops" && cfg.iconPacks.size() == 5);
    const IconPack& ops = cfg.ActiveIcons();
    CHECK(ops.name == "Ops");
    CHECK(ProfileIcon(ops, "Prod DB", "SSH", "ssh", "[EXP]") == "[DB]");        // profile override wins
    CHECK(ProfileIcon(ops, "Other", "SSH", "ssh", "[EXP]") == "[EXP]");         // explicit profile.icon next
    CHECK(ProfileIcon(ops, "Other", "SSH", "ssh", "") == "[SSH]");              // section next
    CHECK(ProfileIcon(ops, "Other", "Custom", "local", "") == "[LOC]");         // kind next
    CHECK(ProfileIcon(ops, "Other", "Custom", "unknown", "") == "[*]");         // fallback last

    // Round-trip serialization and validation failures.
    IconPack rt;
    std::string err;
    CHECK(ParseIconPackJson(IconPackToJson(ops), rt, &err) && rt.name == "Ops" && rt.fallback == "[*]");
    Json bad;
    CHECK(Json::Parse(R"({"name": "Empty"})", bad) && !ParseIconPackJson(bad, rt, &err));
    CHECK(Json::Parse(R"({"sections": {"SSH": "x"}})", bad) && !ParseIconPackJson(bad, rt, &err));

    // Overriding a built-in pack by name replaces it cleanly.
    IconPack customEmoji;
    customEmoji.name = "Emoji";
    customEmoji.sections["ssh"] = "[LOCK]";
    const auto merged = MergeIconPacks({customEmoji});
    CHECK(merged.size() == 4 && SectionIcon(ActiveIconPack("emoji", merged), "SSH") == "[LOCK]");
}

static void TestApplicationIcon() {
    std::filesystem::path root = std::filesystem::current_path();
    for (int i = 0; i < 5; ++i) {
        if (std::filesystem::exists(root / "src" / "Termi-nous.rc")) break;
        if (!root.has_parent_path() || root == root.parent_path()) { root.clear(); break; }
        root = root.parent_path();
    }
    if (root.empty()) return;
    const std::filesystem::path icoPath = root / "src" / "Termi-nous.ico";
    const std::filesystem::path pngPath = root / "src" / "Termi-nous.png";
    const std::filesystem::path ptPath = root / "tools" / "powertoys-run" / "Images" / "termi-nous.png";

    CHECK(std::filesystem::exists(icoPath));
    CHECK(std::filesystem::exists(pngPath));
    CHECK(std::filesystem::exists(ptPath));

    std::ifstream icoFile(icoPath, std::ios::binary);
    CHECK(icoFile.is_open());
    uint16_t reserved = 0, type = 0, count = 0;
    icoFile.read(reinterpret_cast<char*>(&reserved), 2);
    icoFile.read(reinterpret_cast<char*>(&type), 2);
    icoFile.read(reinterpret_cast<char*>(&count), 2);
    CHECK(reserved == 0 && type == 1 && count >= 7);

    std::ifstream pngFile(pngPath, std::ios::binary);
    CHECK(pngFile.is_open());
    unsigned char pngSig[8] = {};
    pngFile.read(reinterpret_cast<char*>(pngSig), 8);
    CHECK(pngSig[0] == 0x89 && pngSig[1] == 'P' && pngSig[2] == 'N' && pngSig[3] == 'G');
}

static void TestConnectionBook() {
    // Parse connectionBooks setting (strings and {path, overwrite} objects).
    {
        Json root;
        CHECK(Json::Parse(R"({
            "connectionBooks": [
                "C:\\Team\\ops.jsonc",
                {"path": "%USERPROFILE%\\repo\\shared.json", "overwrite": true},
                {"path": ""}
            ]
        })", root));
        const Settings cfg = ParseSettings(root);
        CHECK(cfg.connectionBooks.size() == 2);
        CHECK(cfg.connectionBooks[0].path == "C:\\Team\\ops.jsonc" && !cfg.connectionBooks[0].overwrite);
        CHECK(cfg.connectionBooks[1].path == "%USERPROFILE%\\repo\\shared.json" && cfg.connectionBooks[1].overwrite);
    }

    // A command from a book is marked until the user agrees to it, whatever the book says; and again if it changes.
    {
        Json book, mine = Json::MakeObject();
        CHECK(Json::Parse(R"({"commands": [{"name": "Tidy", "command": "rm x", "fromBook": false}]})", book));
        ConnectionBookSummary sum;
        auto put = MergeConnectionBook(mine, book, true, sum);
        CHECK(put.size() == 1 && put[0].second.at(0)["fromBook"].asBool() && sum.added == 1);
        mine.set("commands", put[0].second);
        CHECK(ParseSettings(mine).commands.at(0).fromBook);
        Json agreed = mine["commands"].at(0), list = Json::MakeArray();
        agreed.set("fromBook", false);
        list.push(agreed);
        mine.set("commands", list);
        CHECK(!ParseSettings(mine).commands.at(0).fromBook && MergeConnectionBook(mine, book, true, sum).empty());
        CHECK(!BuildConnectionBook(mine)["commands"].at(0).has("fromBook"));
        CHECK(Json::Parse(R"({"commands": [{"name": "Tidy", "command": "rm y"}]})", book));
        put = MergeConnectionBook(mine, book, true, sum);
        CHECK(put.size() == 1 && put[0].second.at(0)["fromBook"].asBool() && put[0].second.at(0)["command"].asString() == "rm y");
    }

    // BuildConnectionBook strips secret-like fields and omits empty sections.
    {
        Json settings;
        CHECK(Json::Parse(R"({
            "hosts": [{"name": "Prod Web", "host": "web.example.com", "user": "ops", "password": "leak"}],
            "rdpHosts": [{"name": "Jump", "host": "rdp.example.com"}],
            "serialPorts": [],
            "commands": [{"name": "Status", "command": "git status", "token": "bad"}]
        })", settings));
        const Json book = BuildConnectionBook(settings, "Platform");
        CHECK(book["format"].asString() == "termi-nous-connection-book" && book["version"].asInt() == 1 &&
              book["name"].asString() == "Platform");
        CHECK(book["hostLookup"].size() == 2 && !book.has("hosts") && !book.has("rdpHosts") && !book.has("serialPorts"));
        CHECK(HostsFor(book, "ssh").size() == 1 && HostsFor(book, "ssh").at(0)["host"].asString() == "web.example.com" &&
              HostsFor(book, "rdp").at(0)["name"].asString() == "Jump" && book.Dump().find("leak") == std::string::npos);
        CHECK(book["commands"].size() == 1 && !book["commands"].at(0).has("token"));
        std::string err;
        CHECK(ValidateConnectionBook(book, err));
    }

    // ValidateConnectionBook rejects malformed books.
    {
        std::string err;
        Json bad;
        CHECK(Json::Parse(R"({"format":"other","hosts":[]})", bad) && !ValidateConnectionBook(bad, err));
        CHECK(Json::Parse(R"({"unrelated": 1})", bad) && !ValidateConnectionBook(bad, err));
        CHECK(Json::Parse(R"({"hosts": "not-array"})", bad) && !ValidateConnectionBook(bad, err));
        CHECK(Json::Parse(R"({"hosts": [{"host": "no-name.example"}]})", bad) && !ValidateConnectionBook(bad, err));
    }

    // MergeConnectionBook: non-overwrite preserves local entries; overwrite updates in place; idempotent when unchanged.
    {
        Json current, book;
        CHECK(Json::Parse(R"({
            "hosts": [{"name": "Prod Web", "host": "custom.local", "port": 22}],
            "commands": [{"name": "Status", "command": "git status"}]
        })", current));
        CHECK(Json::Parse(R"({
            // Team shared JSONC book with trailing commas
            "format": "termi-nous-connection-book",
            "version": 1,
            "hosts": [
                {"name": "prod web", "host": "web.team.internal", "port": 2222, "password": "strip"},
                {"name": "Staging DB", "host": "db.team.internal", "port": 22},
            ],
            "serialPorts": [{"name": "Switch", "port": "COM3", "baud": 115200}],
            "commands": [{"name": "Status", "command": "git status"}],
        })", book));
        std::string err;
        CHECK(ValidateConnectionBook(book, err));

        ConnectionBookSummary s1;
        const auto c1 = MergeConnectionBook(current, book, false, s1);
        CHECK(s1.added == 2 && s1.updated == 0 && s1.skipped == 2 && c1.size() == 3);
        // Existing "Prod Web" kept its local host; "Staging DB" was appended; "serialPorts" added; unchanged "commands" omitted.
        Json after = WithChanges(current, c1);
        const Json ssh = HostsFor(after, "ssh");
        CHECK(ssh.size() == 2 && ssh.at(0)["host"].asString() == "custom.local" && ssh.at(1)["name"].asString() == "Staging DB");
        CHECK(after["hostLookup"].size() == 2 && after["hosts"].size() == 0 && after["serialPorts"].size() == 1);

        // Apply changes and merge again with overwrite=true: updates "Prod Web" in place (stripping password).
        ConnectionBookSummary s2;
        const auto c2 = MergeConnectionBook(after, book, true, s2);
        CHECK(s2.added == 0 && s2.updated == 1 && s2.skipped == 3 && c2.size() == 1 && c2[0].first == "hostLookup");
        const Json web = HostsFor(WithChanges(after, c2), "ssh").at(0);
        CHECK(web["host"].asString() == "web.team.internal" && web["port"].asInt() == 2222 && !web.has("password"));

        // Second overwrite merge is completely idempotent (zero changes).
        for (const auto& [k, v] : c2) after.set(k, v);
        ConnectionBookSummary s3;
        const auto c3 = MergeConnectionBook(after, book, true, s3);
        CHECK(c3.empty() && !s3.changed() && s3.skipped == 4);
    }

#ifdef _WIN32
    const std::wstring expanded = ResolveConnectionBookPath("%TEMP%\\book.jsonc");
    CHECK(!expanded.empty() && expanded.find(L'%') == std::wstring::npos && expanded.rfind(L"\\book.jsonc") != std::wstring::npos);
#endif
}

static void TestCredentials() {
    // What names one, and a new name for it, everywhere in the settings.
    Json settings;
    CHECK(Json::Parse(R"({
        "hostLookup": [{"name": "nas", "host": "1.2.3.4", "plugins": {"vnc": {"passwordFrom": "vault:Web"}, "rdp": [{"name": "nas 2", "passwordFrom": "vault:web"}]}}],
        "profiles": [{"name": "Shell", "environment": {"KEY": "vault:web", "OTHER": "vault:web2"}}],
        "networkMap": {"snmp": {"communityFrom": "vault:web"}},
        "note": "cred:Web"})", settings));
    CHECK((CredentialUses(settings, "vault:web") == std::vector<std::string>{"nas", "nas 2", "Shell", "Network Map"}));
    CHECK((CredentialUses(settings, "cred:web") == std::vector<std::string>{"note"}) && CredentialUses(settings, "op:web").empty() &&
          CredentialUses(Json(), "vault:web").empty());
    const auto renamed = CredentialRenamed(settings, "vault:web", "vault:new");
    CHECK(renamed.size() == 3 && renamed[1].first == "profiles" && renamed[1].second.at(0)["environment"]["KEY"].asString() == "vault:new" &&
          renamed[1].second.at(0)["environment"]["OTHER"].asString() == "vault:web2" && CredentialRenamed(settings, "vault:none", "vault:new").empty());

#ifdef _WIN32
    // In Windows Credential Manager, with names of this test alone.
    const std::string base = "tn_unit_test_cred_" + std::to_string(GetCurrentProcessId());
    const std::string a = "cred:" + base, b = "cred:" + base + "_b", v = "vault:" + base;
    std::string ref, error, secret;
    const auto find = [](const std::string& r) {
        for (const SavedCredential& c : ListCredentials())
            if (c.ref == r) return c;
        return SavedCredential{};
    };
    CHECK(SaveBuiltInSecret("cred", base, "me", "first", ref, error) && ref == a && SaveBuiltInSecret("cred", base + "_b", "", "other", ref, error));
    CHECK(SaveBuiltInSecret("vault", base, "ignored", "kept", ref, error) && ref == v && !SaveBuiltInSecret("vault", "bad name", "", "x", ref, error));
    CHECK(find(a).user == "me" && find(a).renamable && find(a).hasUser && !find(a).own && find(v).keptIn == "Secret Vault" && !find(v).hasUser);
    // Only the user name; only the secret.
    CHECK(ChangeCredential(a, "", "you", "", ref, error) && ref == a && find(a).user == "you" && ReadCredentialRef(a, secret) && secret == "first");
    CHECK(ChangeCredential(a, base, "you", "p\xC3\xA4ss", ref, error) && ReadCredentialRef(a, secret) && secret == "p\xC3\xA4ss");
    // A name that is taken, whatever its capitals, is refused, and both stay.
    CHECK(!ChangeCredential(a, base + "_B", "you", "lost", ref, error) && error.find("already") != std::string::npos);
    CHECK(ReadCredentialRef(b, secret) && secret == "other" && ReadCredentialRef(a, secret) && secret == "p\xC3\xA4ss");
    CHECK(!ChangeCredential(a, "Termi-nous x", "", "", ref, error) && !ChangeCredential(a, "x*", "", "", ref, error) &&
          !ChangeCredential(v, "bad name", "", "", ref, error) && !ChangeCredential("op:x", "", "", "x", ref, error) &&
          !ChangeCredential(a, "", "", std::string(3000, 'x'), ref, error) && !ChangeCredential("cred:" + base + "_none", "", "", "x", ref, error));
    // New names: other capitals alone, and another.
    CHECK(ChangeCredential(v, "TN" + base.substr(2), "", "", ref, error) && ref == "vault:TN" + base.substr(2) && find(v).ref.empty() && ReadCredentialRef(ref, secret) && secret == "kept");
    CHECK(ChangeCredential(ref, base, "", "newer", ref, error) && ref == v && ReadCredentialRef(v, secret) && secret == "newer");
    CHECK(ChangeCredential(a, base + "_c", "you", "", ref, error) && find(a).ref.empty() && ReadCredentialRef(ref, secret) && secret == "p\xC3\xA4ss" && DeleteCredential(ref));
    // Another program's: its bytes stay bytes, what else it saved stays, and it isn't renamed.
    {
        std::wstring target = Utf8ToWide(base), comment = L"theirs";
        std::string blob = "abcd";
        CREDENTIALW c{};
        c.Type = CRED_TYPE_GENERIC;
        c.TargetName = target.data();
        c.Comment = comment.data();
        c.CredentialBlob = reinterpret_cast<BYTE*>(blob.data());
        c.CredentialBlobSize = 4;
        c.Persist = CRED_PERSIST_SESSION;
        CHECK(CredWriteW(&c, 0) && !find(a).renamable && ChangeCredential(a, "", "u", "xyz", ref, error));
        PCREDENTIALW got = nullptr;
        CHECK(CredReadW(target.c_str(), CRED_TYPE_GENERIC, 0, &got));
        if (got) {
            CHECK(got->CredentialBlobSize == 3 && memcmp(got->CredentialBlob, "xyz", 3) == 0 && comment == got->Comment && got->Persist == CRED_PERSIST_SESSION);
            CredFree(got);
        }
    }
    // Termi-nous's own are listed, but can't be named by a host or renamed.
    const std::string own = "Termi-nous VNC " + base + ":5900";
    {
        std::wstring target = Utf8ToWide(own), user = L"VNC";
        CREDENTIALW c{};
        c.Type = CRED_TYPE_GENERIC;
        c.TargetName = target.data();
        c.UserName = user.data();
        c.CredentialBlob = reinterpret_cast<BYTE*>(user.data());
        c.CredentialBlobSize = 1;
        c.Persist = CRED_PERSIST_SESSION;
        CHECK(CredWriteW(&c, 0));
    }
    const std::vector<std::string> refs = ListCredentialRefs();
    CHECK(find("cred:" + own).own && find("cred:" + own).name == "VNC " + base + ":5900" && std::find(refs.begin(), refs.end(), "cred:" + own) == refs.end() &&
          std::find(refs.begin(), refs.end(), a) != refs.end());
    CHECK(!ChangeCredential("cred:" + own, base + "_d", "", "", ref, error) && ChangeCredential("cred:" + own, "", "", "pw", ref, error) && ReadCredentialRef("cred:" + own, secret) && secret == "pw");
    for (const std::string& r : {a, b, v, "cred:" + own}) CHECK(DeleteCredential(r, &error));
    CHECK(!DeleteCredential(a, &error) && !DeleteCredential("bw:x", &error) && find(a).ref.empty());
#endif
}

static void TestSecretVault() {
    // Name validation and reference parsing.
    CHECK(ValidateVaultSecretName("openai_key").empty());
    CHECK(ValidateVaultSecretName("prod/db-pass:1.0").empty());
    for (const char* bad : {"", " lead", "trail ", "has space", "wild*card", "q?mark", "line\nbreak"}) {
        CHECK(!ValidateVaultSecretName(bad).empty());
    }
    std::string ref;
    CHECK(ParseVaultRef("vault:openai_key", ref) && ref == "openai_key");
    CHECK(!ParseVaultRef("plain_value", ref) && !ParseVaultRef("vault:", ref) && !ParseVaultRef("vault:bad*name", ref));
    CHECK(VaultCredentialTarget("db_pass") == L"Termi-nous Secret: db_pass");

    // Environment resolution: substitutes known refs, preserves plain values, omits missing refs.
    {
        const std::vector<std::pair<std::string, std::string>> in = {
            {"PLAIN", "hello"},
            {"API_KEY", "vault:prod_api"},
            {"MISSING_KEY", "vault:does_not_exist"},
        };
        std::vector<std::string> missing;
        const auto resolved = ResolveVaultEnvironment(
            in,
            [](const std::string& name, std::string& out) {
                if (name == "prod_api") {
                    out = "sk-live-secret";
                    return true;
                }
                return false;
            },
            &missing);
        CHECK(resolved.size() == 2 && resolved[0].first == "PLAIN" && resolved[0].second == "hello" &&
              resolved[1].first == "API_KEY" && resolved[1].second == "sk-live-secret");
        CHECK(missing.size() == 1 && missing[0] == "does_not_exist");
    }

    std::string wipeMe = "sensitive";
    WipeString(wipeMe);
    CHECK(wipeMe.empty());
    std::vector<wchar_t> wbuf = {L'a', L'b', L'c'};
    WipeWideBuffer(wbuf);
    CHECK(wbuf.empty());

#ifdef _WIN32
    // Real Windows Credential Manager round-trip + ConPTY environment injection.
    const std::string testName = "tn_unit_test_secret_9f2a";
    std::string err;
    DeleteVaultSecret(testName);  // clean slate
    CHECK(SetVaultSecret(testName, "initial_val_1", &err));
    const auto names = ListVaultSecrets();
    CHECK(std::find(names.begin(), names.end(), testName) != names.end());
    std::string got;
    CHECK(GetVaultSecret(testName, got) && got == "initial_val_1");
    CHECK(SetVaultSecret(testName, "vault_val_updated_42", &err));
    CHECK(GetVaultSecret(testName, got) && got == "vault_val_updated_42");
    CHECK(!SetVaultSecret("bad*name", "x", &err) && !SetVaultSecret(testName, "", &err));

    // Start a real ConPTY session with one valid vault ref and one missing vault ref.
    {
        namespace fs = std::filesystem;
        const fs::path outPath = fs::temp_directory_path() / L"tn_vault_env_out.txt";
        std::error_code ec;
        fs::remove(outPath, ec);

        Profile p;
        p.name = "Vault CMD";
        p.kind = "local";
        p.commandLine = "cmd.exe";
        p.shellIntegration = false;
        p.environment = {
            {"TN_INJECTED", "vault:" + testName},
            {"TN_MISSING", "vault:tn_no_such_secret_8e1b"},
        };
        PaneSession pane(101, p, 80, 24, 500, {}, "");
        CHECK(pane.Start(nullptr, &err));
        pane.SendInput("echo GOT=%TN_INJECTED% MISS=%TN_MISSING% > \"" + WideToUtf8(outPath.wstring()) + "\"\r");
        pane.SendInput("exit 0\r");
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
        while (!pane.hasExited() && std::chrono::steady_clock::now() < deadline) {
            pane.DrainOutput(true);
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
        }
        pane.DrainOutput(true);
        pane.Terminate();

        std::ifstream f(outPath, std::ios::binary);
        std::string line((std::istreambuf_iterator<char>(f)), {});
        CHECK(line.find("GOT=vault_val_updated_42") != std::string::npos);
        CHECK(line.find("vault:tn_no_such_secret_8e1b") == std::string::npos);
        // Terminal should also have printed the missing-secret notice.
        const std::string screen = SessionText(pane.terminal());
        CHECK(screen.find("tn_no_such_secret_8e1b") != std::string::npos);
        fs::remove(outPath, ec);
    }

    CHECK(DeleteVaultSecret(testName, &err));
    CHECK(!GetVaultSecret(testName, got));
#endif
}

static void TestAuditLog() {
    // Timestamp formatting and JSONL serialization with secret redaction.
    CHECK(FormatAuditTimestamp(0) == "1970-01-01T00:00:00Z");
    {
        AuditEvent start;
        start.timestamp = "2026-12-06T12:00:00Z";
        start.type = "session_start";
        start.sessionId = 7;
        start.profile = "Prod SSH";
        start.kind = "ssh";
        start.cwd = "C:\\work";
        start.elevated = true;
        Json j;
        CHECK(Json::Parse(FormatAuditLine(start), j));
        CHECK(j["ts"].asString() == "2026-12-06T12:00:00Z" && j["event"].asString() == "session_start" &&
              j["session"].asInt() == 7 && j["profile"].asString() == "Prod SSH" && j["kind"].asString() == "ssh" &&
              j["cwd"].asString() == "C:\\work" && j["elevated"].asBool());
    }
    {
        AuditEvent cmd;
        cmd.timestamp = "2026-12-06T12:00:05Z";
        cmd.type = "command";
        cmd.sessionId = 7;
        cmd.detail = "curl -H \"Authorization: Bearer tok_secret99\" --password=hunter2 https://u:pass@host/api && set DB_PASSWORD=topsecret";
        Json j;
        CHECK(Json::Parse(FormatAuditLine(cmd), j));
        const std::string logged = j["command"].asString();
        CHECK(logged.find("tok_secret99") == std::string::npos && logged.find("hunter2") == std::string::npos &&
              logged.find(":pass@") == std::string::npos && logged.find("topsecret") == std::string::npos &&
              logged.find("[REDACTED]") != std::string::npos && logged.find("curl") != std::string::npos);
    }
    {
        AuditEvent end;
        end.timestamp = "2026-12-06T12:01:00Z";
        end.type = "session_end";
        end.sessionId = 7;
        end.hasExitCode = true;
        end.exitCode = 42;
        Json j;
        CHECK(Json::Parse(FormatAuditLine(end), j) && j["exitCode"].asInt() == 42);
    }

    // Config parsing and profile inheritance for auditLogging.
    {
        Json root;
        CHECK(Json::Parse(R"({
            "auditLogging": true,
            "logDirectory": "C:\\Logs\\Termi-nous",
            "profiles": [
                {"name": "Base", "commandLine": "cmd.exe", "auditLogging": true},
                {"name": "Prod", "inherits": "Base", "logging": true}
            ]
        })", root));
        const Settings cfg = ParseSettings(root);
        CHECK(cfg.auditLogging && cfg.logDirectory == "C:\\Logs\\Termi-nous");
        const Profile* prod = cfg.FindProfile("Prod");
        CHECK(prod && prod->auditLogging && prod->logging);
    }

    // Nested log directory creation, audit.jsonl appending, and unique .cast path generation.
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / L"tn_audit_unit_test";
    const fs::path nested = root / L"deep" / L"logs";
    std::error_code ec;
    fs::remove_all(root, ec);

    const std::string nestedUtf8 = WideToUtf8(nested.wstring());
    std::string err;
    AuditEvent ev;
    ev.timestamp = "2026-12-06T12:00:00Z";
    ev.type = "session_start";
    ev.sessionId = 1;
    ev.profile = "Prod: API / v2";
    CHECK(AppendAuditEvent(nestedUtf8, ev, &err));
    const fs::path auditFile(ResolveAuditLogPath(nestedUtf8));
    CHECK(fs::is_regular_file(auditFile, ec));

    const std::time_t fixedTime = 1765022400;
    const std::wstring cast1 = MakeRecordingPath(nestedUtf8, 1, "Prod: API / v2", fixedTime);
    CHECK(cast1.find(L"session-1-prod-api-v2-") != std::wstring::npos && cast1.rfind(L".cast") == cast1.size() - 5);
    { std::ofstream(fs::path(cast1)) << "{}\n"; }
    const std::wstring cast2 = MakeRecordingPath(nestedUtf8, 1, "Prod: API / v2", fixedTime);
    CHECK(cast2 != cast1 && cast2.find(L"-2.cast") != std::wstring::npos);

#ifdef _WIN32
    // A session that ends while its output is still being shown: its end is noted by its own thread, with the folder
    // the output names, which changes meanwhile.
    {
        struct Ending : ISession {
            std::function<void(const char*, size_t)> onData;
            std::function<void(int)> onExit;
            std::thread thread;
            std::atomic<bool> go{false};
            int delay = 0;
            bool Start(int, int, std::string*) override {
                thread = std::thread([this] {
                    while (!go) std::this_thread::yield();
                    for (volatile int w = 0; w < delay; w = w + 1) {}
                    onExit(0);
                });
                return true;
            }
            void Write(const std::string&) override { go = true; }
            void Resize(int, int) override {}
            void Terminate() override {
                go = true;
                if (thread.joinable()) thread.join();
            }
            bool IsAlive() const override { return true; }
        };
        Ending* made = nullptr;
        SetPluginSessionFactory([&](const Profile&, std::function<void(const char*, size_t)> onData,
                                    std::function<void(int)> onExit) -> std::unique_ptr<ISession> {
            auto s = std::make_unique<Ending>();
            s->onData = std::move(onData);
            s->onExit = std::move(onExit);
            made = s.get();
            s->delay = rand() % 60000;
            return s;
        });
        Profile p;
        p.type = ProfileType::Plugin;
        const fs::path endDir = root / L"ending";
        for (int i = 0; i < 200; ++i) {
            PaneSession pane(1, p, 80, 24, 1000, {}, WideToUtf8(endDir.wstring()), true);
            CHECK(pane.Start(nullptr));
            std::string out;
            for (int k = 0; k < 300; ++k) out += "\x1b]7;file://pc/" + std::string(200 + k * 10, 'd') + "/last\x07";
            made->onData(out.data(), out.size());
            made->Write("");
            while (pane.DrainOutput(true, nullptr, 4096) || pane.HasPendingOutput()) {}
            pane.Terminate();
        }
        SetPluginSessionFactory(nullptr);
        std::ifstream af(ResolveAuditLogPath(WideToUtf8(endDir.wstring())), std::ios::binary);
        std::string line;
        int ends = 0;
        while (std::getline(af, line)) ends += line.find("\"event\":\"session_end\"") != std::string::npos;
        CHECK(ends == 200);
    }

    for (const char* asks : {"[sudo] password for me: ", "me@host's password:", "Enter passphrase for key '/x/id_rsa': ", "Enter PIN for key:",
                             "Passwort:", "Verification code: "})
        CHECK(AsksForSecret(asks));
    for (const char* plain : {"", "C:\\password>", "PS C:\\> echo password", "me@host:~$ ", "Shipping:", "Name:", "~/pins:"})
        CHECK(!AsksForSecret(plain));
    // What is typed where a password is asked for isn't logged, nor kept as a command.
    {
        const fs::path hidden = root / L"hidden";
        Profile p;
        p.name = "Hidden";
        p.kind = "local";
        p.commandLine = "powershell.exe -NoProfile -Command \"$null = Read-Host -AsSecureString 'Password'; 'got it'; Read-Host 'Name'\"";
        p.shellIntegration = false;
        PaneSession pane(98, p, 80, 24, 1000, {}, WideToUtf8(hidden.wstring()), true);
        CHECK(pane.Start(nullptr, &err));
        const auto shows = [&](const char* text) {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
            while (std::chrono::steady_clock::now() < deadline) {
                pane.DrainOutput(true);
                std::string all;
                for (int64_t i = pane.terminal().firstLine(); i < pane.terminal().endLine(); ++i)
                    all += WideToUtf8(U32ToWide(pane.terminal().LineText(i)));
                if (all.find(text) != std::string::npos) return true;
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            }
            return false;
        };
        CHECK(shows("Password:"));
        for (char c : std::string("Hush7zebra")) pane.SendInput(std::string(1, c));
        pane.SendInput("\r");
        CHECK(shows("Name:"));
        for (char c : std::string("Ada")) pane.SendInput(std::string(1, c));
        pane.SendInput("\r");
        pane.Terminate();
        std::ifstream af(ResolveAuditLogPath(WideToUtf8(hidden.wstring())), std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(af)), {});
        CHECK(text.find("Hush") == std::string::npos && text.find("[REDACTED]") != std::string::npos && text.find("Ada") != std::string::npos);
    }

    // Real PaneSession with audit logging, secret input exclusion, on-demand asciicast recording and resize event.
    {
        const fs::path liveDir = root / L"pane";
        Profile p;
        p.name = "Audit CMD";
        p.kind = "local";
        p.commandLine = "cmd.exe";
        p.shellIntegration = false;
        PaneSession pane(99, p, 80, 24, 1000, {}, WideToUtf8(liveDir.wstring()), true);
        CHECK(pane.Start(nullptr, &err));
        CHECK(!pane.isRecording());
        CHECK(pane.StartRecording(&err) && pane.isRecording());
        const std::string castPath = pane.recordingPath();
        pane.Resize(92, 28);
        pane.SendInput("echo hello DB_PASSWORD=MyUnitSecret99\r");
        pane.SendSecret("VaultSecretPass42\r");
        pane.SendInput("exit 0\r");
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
        while (!pane.hasExited() && std::chrono::steady_clock::now() < deadline) {
            pane.DrainOutput(true);
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
        }
        pane.DrainOutput(true);
        pane.StopRecording();
        pane.Terminate();

        // Check audit.jsonl content.
        std::ifstream af(ResolveAuditLogPath(WideToUtf8(liveDir.wstring())), std::ios::binary);
        std::string auditText((std::istreambuf_iterator<char>(af)), {});
        CHECK(auditText.find("\"event\":\"session_start\"") != std::string::npos);
        CHECK(auditText.find("\"event\":\"recording_start\"") != std::string::npos);
        CHECK(auditText.find("\"event\":\"recording_stop\"") != std::string::npos);
        CHECK(auditText.find("\"event\":\"session_end\"") != std::string::npos);
        CHECK(auditText.find("\"event\":\"command\"") != std::string::npos);
        CHECK(auditText.find("DB_PASSWORD=[REDACTED]") != std::string::npos);
        CHECK(auditText.find("MyUnitSecret99") == std::string::npos);
        CHECK(auditText.find("VaultSecretPass42") == std::string::npos);

        // Check asciicast v2 header, output events, and resize event.
        std::ifstream cf(Utf8ToWide(castPath), std::ios::binary);
        std::string firstLine, rest;
        CHECK(static_cast<bool>(std::getline(cf, firstLine)));
        Json header;
        CHECK(Json::Parse(firstLine, header) && header["version"].asInt() == 2 && header["width"].asInt() == 80 &&
              header["height"].asInt() == 24 && header["title"].asString() == "Audit CMD");
        rest.assign((std::istreambuf_iterator<char>(cf)), {});
        CHECK(rest.find(",\"r\",\"92x28\"]") != std::string::npos);
        CHECK(rest.find(",\"o\",") != std::string::npos);
    }
#endif
    fs::remove_all(root, ec);
}

static void TestSshKeys() {
    // SHA-256 FIPS 180-4 vectors in OpenSSH SHA256:<base64-no-pad> format.
    CHECK(Sha256Fingerprint({}) == "SHA256:47DEQpj8HBSa+/TImW+5JCeuQeRkm5NMpJWZG3hSuFU");
    CHECK(Sha256Fingerprint({'a', 'b', 'c'}) == "SHA256:ungWv48Bz+pBQUDeXa4iI7ADYaOWF3qctBD/YfIAFa0");
    std::vector<uint8_t> dec;
    CHECK(DecodeBase64("YWJj", dec) && dec == std::vector<uint8_t>({'a', 'b', 'c'}));
    CHECK(DecodeBase64("YWI=\r\n", dec) && dec == std::vector<uint8_t>({'a', 'b'}));
    CHECK(!DecodeBase64("not!base64", dec) && !DecodeBase64("", dec));

    // Public key parsing.
    PublicKeyParsed pk;
    CHECK(ParsePublicKeyLine("ssh-ed25519 YWJj user@host\r\n", pk) && pk.algorithm == "Ed25519" &&
          pk.fingerprint == "SHA256:ungWv48Bz+pBQUDeXa4iI7ADYaOWF3qctBD/YfIAFa0" && pk.comment == "user@host");
    CHECK(ParsePublicKeyLine("sk-ssh-ed25519@openssh.com YWJj yubikey", pk) && pk.algorithm == "Ed25519 (FIDO2)" &&
          pk.comment == "yubikey");
    CHECK(ParsePublicKeyLine("ecdsa-sha2-nistp256 YWJj", pk) && pk.algorithm == "ECDSA" && pk.comment.empty());
    CHECK(!ParsePublicKeyLine("# comment", pk) && !ParsePublicKeyLine("", pk) && !ParsePublicKeyLine("bogus YWJj", pk) &&
          !ParsePublicKeyLine("ssh-ed25519 !!!", pk));

    // Private key detection and PEM encryption detection.
    CHECK(LooksLikePrivateKey("-----BEGIN OPENSSH PRIVATE KEY-----\nAAA\n-----END OPENSSH PRIVATE KEY-----\n"));
    CHECK(LooksLikePrivateKey("-----BEGIN RSA PRIVATE KEY-----\nAAA\n-----END RSA PRIVATE KEY-----\n"));
    CHECK(!LooksLikePrivateKey("ssh-ed25519 AAAAC3Nza user@host\n"));
    CHECK(IsEncryptedPrivateKey("-----BEGIN ENCRYPTED PRIVATE KEY-----\nAAA\n-----END ENCRYPTED PRIVATE KEY-----\n"));
    CHECK(IsEncryptedPrivateKey("-----BEGIN RSA PRIVATE KEY-----\nProc-Type: 4,ENCRYPTED\nDEK-Info: AES-128-CBC,00\n"));

    // Key name and comment validation.
    CHECK(ValidateKeyName("id_ed25519").empty() && ValidateKeyName("deploy-prod_2.pem").empty());
    for (const char* bad : {"", "-flag", ".hidden", "trail.", "a..b", "a/b", "a\\b", "a:b", "key.pub", "config",
                            "known_hosts", "authorized_keys", "CON", "nul.txt", "bad\nname"}) {
        CHECK(!ValidateKeyName(bad).empty());
    }
    CHECK(ValidateKeyComment("me@laptop").empty() && ValidateKeyComment("").empty());
    CHECK(!ValidateKeyComment("line1\nline2").empty());

    // Keygen command line building.
    {
        SshKeySpec ed{"id_ed25519", SshKeyType::Ed25519, "dev box"};
        const std::wstring cmd = BuildKeygenCommandLine(ed, L"C:\\My Keys\\id_ed25519", "");
        CHECK(cmd.find(L"ssh-keygen.exe -q -t ed25519") == 0);
        CHECK(cmd.find(L"-C \"dev box\"") != std::wstring::npos);
        CHECK(cmd.find(L"-f \"C:\\My Keys\\id_ed25519\"") != std::wstring::npos);
        CHECK(cmd.find(L"-N \"\"") != std::wstring::npos);
        CHECK(cmd.find(L"-b ") == std::wstring::npos);

        SshKeySpec rsa{"id_rsa", SshKeyType::Rsa4096, ""};
        const std::wstring locked = BuildKeygenCommandLine(rsa, L"C:\\k\\id_rsa", "pw-secret");
        CHECK(locked.find(L"-t rsa -b 4096") != std::wstring::npos);
        // A passphrase never goes on the command line (other programs can read it there): ssh-keygen asks for it.
        CHECK(locked.find(L"pw-secret") == std::wstring::npos && locked.find(L"-N") == std::wstring::npos);
        SshKeySpec sk{"id_sk", SshKeyType::Ed25519Sk, ""};
        CHECK(BuildKeygenCommandLine(sk, L"C:\\k\\id_sk", "").find(L"-t ed25519-sk") != std::wstring::npos);
    }

    // Known hosts parsing and surgical line removal.
    {
        const std::string kh =
            "# Team hosts\r\n"
            "example.com ssh-ed25519 YWJj\r\n"
            "\r\n"
            "|1|salt=|hash= ssh-rsa YWJj\r\n"
            "@revoked bad.host ecdsa-sha2-nistp256 YWJj\r\n";
        const auto entries = ParseKnownHosts(kh);
        CHECK(entries.size() == 3);
        if (entries.size() == 3) {
            CHECK(entries[0].lineIndex == 1 && entries[0].hosts == "example.com" && entries[0].algorithm == "Ed25519" &&
                  !entries[0].hashed && entries[0].marker.empty() &&
                  entries[0].fingerprint == "SHA256:ungWv48Bz+pBQUDeXa4iI7ADYaOWF3qctBD/YfIAFa0");
            CHECK(entries[1].lineIndex == 3 && entries[1].hashed && entries[1].algorithm == "RSA");
            CHECK(entries[2].lineIndex == 4 && entries[2].marker == "@revoked" && entries[2].hosts == "bad.host" &&
                  entries[2].algorithm == "ECDSA");
        }
        const std::string trimmed = RemoveKnownHostLine(kh, 3);
        CHECK(trimmed.find("# Team hosts\r\n") == 0);
        CHECK(trimmed.find("example.com") != std::string::npos);
        CHECK(trimmed.find("|1|salt=") == std::string::npos);
        CHECK(trimmed.find("@revoked bad.host") != std::string::npos);
    }

#ifdef _WIN32
    // Real ssh-keygen.exe generation, passphrase detection, import, known_hosts file editing and deletion in temp dirs.
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / L"tn_ssh_keys_unit_test";
    const fs::path dir2 = fs::temp_directory_path() / L"tn_ssh_keys_import_test";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::remove_all(dir2, ec);
    std::string error;

    // Generate an unencrypted Ed25519 key and an encrypted Ed25519 key.
    CHECK(GenerateSshKey(dir.wstring(), {"id_plain", SshKeyType::Ed25519, "plain@test"}, "", error));
    // With a passphrase: refused with no askpass to give it; given by one (here a script answering it, standing in for
    // Termi-nous asking the plugin's broker), the key is locked with it.
    CHECK(!GenerateSshKey(dir.wstring(), {"id_locked", SshKeyType::Ed25519, "locked@test"}, "secret-pass-42", error));
    CHECK(error.find("safely") != std::string::npos);
    fs::create_directories(dir, ec);
    const fs::path askpass = dir / L"askpass.cmd";
    {
        std::ofstream f(askpass, std::ios::binary);
        f << "@echo secret-pass-42\r\n";
    }
    CHECK(GenerateSshKey(dir.wstring(), {"id_locked", SshKeyType::Ed25519, "locked@test"}, "secret-pass-42", error,
                         {L"SSH_ASKPASS=" + askpass.wstring(), L"SSH_ASKPASS_REQUIRE=force"}));
    fs::remove(askpass, ec);
    CHECK(!GenerateSshKey(dir.wstring(), {"id_plain", SshKeyType::Ed25519, "dup"}, "", error));  // no overwrite

    const auto listed = ListSshKeys(dir.wstring());
    CHECK(listed.size() == 2);
    if (listed.size() == 2) {
        CHECK(listed[0].name == "id_locked" && listed[0].algorithm == "Ed25519" && listed[0].encrypted &&
              listed[0].hasPrivate && listed[0].hasPublic && listed[0].comment == "locked@test" &&
              listed[0].fingerprint.rfind("SHA256:", 0) == 0);
        CHECK(listed[1].name == "id_plain" && listed[1].algorithm == "Ed25519" && !listed[1].encrypted &&
              listed[1].hasPrivate && listed[1].hasPublic && listed[1].comment == "plain@test" &&
              listed[1].fingerprint.rfind("SHA256:", 0) == 0);

        // Import id_plain (without copying its .pub first, into a separate source path) and verify .pub derivation + matching fingerprint.
        const fs::path standalone = dir / L"export_plain";
        fs::copy_file(dir / L"id_plain", standalone, ec);
        CHECK(ImportSshKey(dir2.wstring(), standalone.wstring(), "imported_plain", error));
        const auto imported = ListSshKeys(dir2.wstring());
        CHECK(imported.size() == 1 && imported[0].name == "imported_plain" && imported[0].hasPublic &&
              imported[0].fingerprint == listed[1].fingerprint);
        // Reject importing a non-key file.
        const fs::path notAKey = dir / L"readme.txt";
        { std::ofstream(notAKey) << "hello world\n"; }
        CHECK(!ImportSshKey(dir2.wstring(), notAKey.wstring(), "bad_key", error));

        // Delete removes private and .pub files.
        CHECK(DeleteSshKey(listed[0], error));
        CHECK(!fs::exists(dir / L"id_locked", ec) && !fs::exists(dir / L"id_locked.pub", ec));
    }

    // Known hosts file read and removal on disk.
    {
        std::ofstream(dir / L"known_hosts", std::ios::binary)
            << "# header\n"
            << "host1.test ssh-ed25519 YWJj\n"
            << "host2.test ssh-ed25519 YWJj\n";
    }
    std::vector<KnownHostEntry> khEntries;
    CHECK(ReadKnownHostsFile(dir.wstring(), khEntries, error) && khEntries.size() == 2);
    CHECK(RemoveKnownHostEntry(dir.wstring(), khEntries[0].lineIndex, error));
    CHECK(ReadKnownHostsFile(dir.wstring(), khEntries, error) && khEntries.size() == 1 && khEntries[0].hosts == "host2.test");

    fs::remove_all(dir, ec);
    fs::remove_all(dir2, ec);
#endif
}

// What's pasted: one line copied with a line break after it loses the line break; anything else is pasted as it is.
static void TestTrimPastedLine() {
    CHECK(TrimPastedLine(L"hunter2\n") == L"hunter2");
    CHECK(TrimPastedLine(L"hunter2\r\n") == L"hunter2");
    CHECK(TrimPastedLine(L"hunter2\r") == L"hunter2");
    CHECK(TrimPastedLine(L"hunter2") == L"hunter2");
    CHECK(TrimPastedLine(L" pass with spaces \n") == L" pass with spaces ");  // spaces are part of it
    CHECK(TrimPastedLine(L"päss\U0001F511\n") == L"päss\U0001F511");
    // Several lines, or a blank line after it: as they are, so the paste warning still sees them.
    CHECK(TrimPastedLine(L"ls\nrm -rf /\n") == L"ls\nrm -rf /\n");
    CHECK(TrimPastedLine(L"a\r\nb") == L"a\r\nb");
    CHECK(TrimPastedLine(L"a\n\n") == L"a\n\n");
    CHECK(TrimPastedLine(L"a\r\n\r\n") == L"a\r\n\r\n");
    CHECK(TrimPastedLine(L"a\n\r") == L"a\n\r");
    CHECK(TrimPastedLine(L"a\rb\n") == L"a\rb\n");
    // Nothing but line breaks, or nothing.
    CHECK(TrimPastedLine(L"").empty());
    CHECK(TrimPastedLine(L"\n") == L"\n");
    CHECK(TrimPastedLine(L"\r\n") == L"\r\n");
    // A line break at the start isn't the one at the end.
    CHECK(TrimPastedLine(L"\npass\n") == L"\npass\n");
    // Long: only the end is looked at for what's cut.
    const std::wstring longLine(100000, L'x');
    CHECK(TrimPastedLine(longLine + L"\r\n") == longLine);
    // An escape in it is left for the paste warning.
    CHECK(TrimPastedLine(L"a\x1b[31mb\n") == L"a\x1b[31mb");
}

// A host's extra SSH options (-o): what's allowed, how they're typed, saved and read, and where they go.
static void TestHostSshOptions(const Host& base) {
    // Allowed: Key=Value with a value of anything but spaces, quotes and control characters.
    for (const char* v : {"MACs=hmac-sha2-256-etm@openssh.com", "ServerAliveInterval=30", "MACs=-umac-64@openssh.com",
                          "Ciphers=aes256-gcm@openssh.com,aes128-ctr", "UserKnownHostsFile=C:/Users/me/.ssh/kh",
                          "IdentityFile=C:\\keys\\id", "SetEnv=LANG=C", "RemoteCommand=tmux", "ProxyJump=me@b:22",
                          "StrictHostKeyChecking=accept-new", "ControlPath=%h-%p", "x1=y"})
        CHECK(ValidateSshOption(v).empty());
    // Refused: what isn't Key=Value, a value that could split or quote the command line, and the options that run a
    // program, load code or read settings from elsewhere, in any case.
    for (const char* v : {"", "=", "MACs", "MACs=", "=x", "1MACs=x", "-oMACs=x", "MA Cs=x", "M-ACs=x", "MACs=a b",
                          "MACs=a\"b", "MACs=a\tb", "MACs=a\nb", "MACs=a\rb", "MACs=a\x7F", "MACs=\"",
                          "ProxyCommand=calc", "proxycommand=calc", "PROXYCOMMAND=nc %h %p", "LocalCommand=calc",
                          "PermitLocalCommand=yes", "KnownHostsCommand=calc", "PKCS11Provider=C:/x.dll",
                          "SecurityKeyProvider=C:/x.dll", "SmartcardDevice=C:/x.dll", "RemoteForward=8080",
                          "LocalForward=1:a:2", "DynamicForward=1080", "ForwardAgent=yes", "Include=C:/evil", "Match=exec", "Host=x"})
        CHECK(!ValidateSshOption(v).empty());
    CHECK(ValidateSshOption("ProxyCommand=calc").find("~/.ssh/config") != std::string::npos);
    CHECK(!ValidateSshOption("Ciphers=" + std::string(600, 'a')).empty());  // too long
    // Shown in the message without its control characters, and cut short.
    const std::string shown = ValidateSshOption(std::string("bad\x1b[2Joption"));
    CHECK(shown.find('\x1b') == std::string::npos && !shown.empty());
    CHECK(ValidateSshOption(std::string(200, 'z')).size() < 160);
    // A NUL inside one: refused, and nothing after it is lost from the check.
    CHECK(!ValidateSshOption(std::string("MACs=a\0b", 9)).empty());
    // Non-ASCII values (a path with é) pass: they're UTF-8, not spaces or quotes.
    CHECK(ValidateSshOption("UserKnownHostsFile=C:/Users/Ren\xC3\xA9/kh").empty());

    // Typed in the box: spaces, tabs and new lines between them, and a pasted "-o" before one dropped.
    CHECK(ParseSshOptions("").empty() && ParseSshOptions("  \r\n\t ").empty());
    CHECK((ParseSshOptions("MACs=a  ServerAliveInterval=30") == std::vector<std::string>{"MACs=a", "ServerAliveInterval=30"}));
    CHECK((ParseSshOptions("-o MACs=a\r\n-oCiphers=b -o") == std::vector<std::string>{"MACs=a", "Ciphers=b"}));
    CHECK((ParseSshOptions("-x") == std::vector<std::string>{"-x"}));  // kept, so it's refused rather than dropped
    CHECK(JoinSshOptions({"MACs=a", "Ciphers=b"}) == "MACs=a Ciphers=b");
    CHECK(ParseSshOptions(JoinSshOptions({"MACs=a", "Ciphers=b"})) == (std::vector<std::string>{"MACs=a", "Ciphers=b"}));

    // On the host: checked with it, up to 32.
    Host o = base;
    o.options = {"MACs=hmac-sha2-256-etm@openssh.com", "ServerAliveInterval=30"};
    CHECK(ValidateHost(o).empty());
    Host refused = o;
    refused.options.push_back("ProxyCommand=calc.exe");
    CHECK(ValidateHost(refused).find("ProxyCommand") != std::string::npos);
    Host many = base;
    many.options.assign(32, "ServerAliveInterval=30");
    CHECK(ValidateHost(many).empty());
    many.options.push_back("ServerAliveInterval=30");
    CHECK(!ValidateHost(many).empty());
    CHECK(!(o == base));

    // On each command line, each as one -o word, before "--" and the host.
    const std::string session = HostCommandLine(o);
    CHECK(session.find(" -o MACs=hmac-sha2-256-etm@openssh.com -o ServerAliveInterval=30 -- " + o.host) !=
          std::string::npos);
    Tunnel t;
    t.host = o.name;
    t.listenPort = 8080;
    t.targetPort = 80;
    const std::string tunnel = TunnelCommandLine(t, o);
    // The tunnel's RemoteCommand=none comes first, so it's the one ssh keeps.
    const size_t none = tunnel.find(" -o RemoteCommand=none");
    const size_t mine = tunnel.find(" -o MACs=hmac-sha2-256-etm@openssh.com");
    CHECK(none != std::string::npos && mine != std::string::npos && none < mine);
    CHECK(tunnel.find(" -o ServerAliveInterval=30") != std::string::npos);
    // The files sidebar keeps them, after its own RemoteCommand=none and RequestTTY=no.
    Host rc = o;
    rc.options.push_back("RemoteCommand=tmux");
    rc.options.push_back("RequestTTY=yes");
    const std::string sftp = SftpCommandLine(HostCommandLine(rc));
    CHECK(!sftp.empty());
    CHECK(sftp.find(" -o RemoteCommand=none") < sftp.find(" -o RemoteCommand=tmux"));
    CHECK(sftp.find(" -o RequestTTY=no") < sftp.find(" -o RequestTTY=yes"));
    CHECK(sftp.size() > 5 && sftp.compare(sftp.size() - 5, 5, " sftp") == 0);

    // Saved as a list, only when there are some, and read back the same.
    CHECK(!HostToJson(base).has("options"));
    Json saved = HostToJson(o);
    CHECK(saved["options"].isArray() && saved["options"].size() == 2);
    Json list = Json::MakeArray();
    list.push(saved);
    std::vector<std::string> warnings;
    SshSettings loaded = LoadSshSettings(list, Json(), &warnings);
    CHECK(loaded.hosts.size() == 1 && loaded.hosts.at(0) == o && warnings.empty());

    // From settings.json by hand: a string is read as typed in the box; anything else, or a refused option, skips the
    // host with a warning rather than running ssh with it.
    auto load = [](const std::string& json, std::vector<std::string>& w) {
        Json parsed;
        CHECK(Json::Parse(json, parsed));
        w.clear();
        return LoadSshSettings(parsed, Json(), &w).hosts;
    };
    std::vector<std::string> w;
    auto hs = load(R"([{"name":"a","host":"a.example","options":"-o MACs=x ServerAliveInterval=5"}])", w);
    CHECK(hs.size() == 1 && hs.at(0).options == (std::vector<std::string>{"MACs=x", "ServerAliveInterval=5"}));
    for (const char* json : {R"([{"name":"a","host":"a.example","options":["ProxyCommand=calc"]}])",
                             R"([{"name":"a","host":"a.example","options":["LocalCommand=calc","MACs=x"]}])",
                             R"([{"name":"a","host":"a.example","options":[1]}])",
                             R"([{"name":"a","host":"a.example","options":[null]}])",
                             R"([{"name":"a","host":"a.example","options":{"MACs":"x"}}])",
                             R"([{"name":"a","host":"a.example","options":7}])",
                             R"([{"name":"a","host":"a.example","options":["MACs=a b"]}])",
                             R"([{"name":"a","host":"a.example","options":"ProxyCommand=calc"}])"}) {
        CHECK(load(json, w).empty() && w.size() == 1);
    }
    // A shared host file goes through the same check: a refused option there skips that host only.
    hs = load(R"([{"name":"ok","host":"ok.example","options":["MACs=x"]},)"
              R"({"name":"evil","host":"e.example","options":["KnownHostsCommand=calc"]}])", w);
    CHECK(hs.size() == 1 && hs.at(0).name == "ok" && w.size() == 1 && w.at(0).find("evil") != std::string::npos);
}

static void TestHosts() {
    Host h;
    h.name = "Web server";
    h.host = "web.example.com";
    CHECK(ValidateHost(h).empty());
    CHECK(HostCommandLine(h) == "ssh.exe -p 22 -- web.example.com");
    h.user = "CORP\\me";
    h.identityFile = "C:/Users/me/my keys/id";
    h.port = 2222;
    CHECK(ValidateHost(h).empty());
    CHECK(HostCommandLine(h) == "ssh.exe -p 2222 -l CORP\\me -i \"C:/Users/me/my keys/id\" -- web.example.com");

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

    // Jump hosts (-J) and agent forwarding (-A); a tunnel goes through the jump hosts but doesn't forward the agent.
    for (const char* v : {"bastion", "me@bastion:2200", "a@b,c@d:22", "[fe80::1]:22", "CORP+me@j"})
        CHECK(!bad([&](Host& b) { b.jumpHost = v; }));
    for (const char* v : {"me@-oProxyCommand=x", "-oProxyCommand=calc", "a b", "a;b", ",a", "a,", "a,,b", "a,-x", "a\"b", "a/b", "a\nb"})
        CHECK(bad([&](Host& b) { b.jumpHost = v; }));
    Host j = h;
    j.jumpHost = "me@bastion:2200,inner";
    j.forwardAgent = true;
    CHECK(HostCommandLine(j) ==
          "ssh.exe -p 2222 -l CORP\\me -i \"C:/Users/me/my keys/id\" -J me@bastion:2200,inner -A -- web.example.com");
    Tunnel tj;
    tj.host = j.name;
    tj.listenPort = 8080;
    tj.targetPort = 80;
    const std::string tunnelCmd = TunnelCommandLine(tj, j);
    CHECK(tunnelCmd.find(" -J me@bastion:2200,inner ") != std::string::npos && tunnelCmd.find(" -A") == std::string::npos);
    // The files sidebar's sftp, from the tab's command line, keeps them.
    CHECK(SftpCommandLine(HostCommandLine(j)).find("-J me@bastion:2200,inner -A -- web.example.com sftp") !=
          std::string::npos);
    TestHostSshOptions(h);
    Json saved = HostToJson(j);
    Json savedList = Json::MakeArray();
    savedList.push(saved);
    CHECK(saved["jumpHost"].asString() == j.jumpHost && saved["forwardAgent"].asBool(false));
    CHECK(LoadSshSettings(savedList, Json(), nullptr).hosts.at(0) == j);
    CHECK(!HostToJson(h)["jumpHost"].isString() && !HostToJson(h)["forwardAgent"].isBool());
    // Where its password is saved: kept by name only, and checked.
    CHECK(!HostToJson(h).has("passwordFrom"));
    h.passwordFrom = "vault:web_pw";
    CHECK(ValidateHost(h).empty() && HostToJson(h)["passwordFrom"].asString() == "vault:web_pw");
    {
        Json one = Json::MakeArray();
        one.push(HostToJson(h));
        const SshSettings back = LoadSshSettings(one, Json::MakeArray(), nullptr);
        CHECK(back.hosts.size() == 1 && back.hosts[0].passwordFrom == "vault:web_pw" && back.hosts[0] == h);
    }
    h.passwordFrom = "cred:git:https://example.com";
    CHECK(ValidateHost(h).empty());
    for (const char* badRef : {"hunter2", "vault:", "vault:bad*name", "cred:", "cred:a*b", "cred:a\x01" "b"}) {
        h.passwordFrom = badRef;
        CHECK(!ValidateHost(h).empty());
    }
    h.passwordFrom.clear();
    CredentialRef cr;
    CHECK(ParseCredentialRef("vault:web_pw", cr) && cr.kind == CredentialRef::Vault && cr.name == "web_pw");
    CHECK(ParseCredentialRef("cred:MyServer", cr) && cr.kind == CredentialRef::Generic && cr.name == "MyServer");
    CHECK(!ParseCredentialRef("MyServer", cr) && ValidateCredentialRef("").empty());
    // Password managers' entries, read by their plugin: accepted as references, and not read by Credential Manager.
    CHECK(ParseCredentialRef("bw:3f2a-11", cr) && cr.kind == CredentialRef::Manager && cr.manager == "bw" && cr.name == "3f2a-11");
    CHECK(ParseCredentialRef("op:abc123", cr) && cr.manager == "op" && IsManagerRef("op:abc123"));
    CHECK(ParseCredentialRef(R"(keepass:C:\db\work.kdbx|Servers/Router)", cr) && cr.manager == "keepass" &&
          cr.name == R"(C:\db\work.kdbx|Servers/Router)");
    for (const char* badRef : {"bw:", "op:a\x01" "b", "keepass:C:\\db.kdbx", "keepass:|entry", "keepass:C:\\db.kdbx|"})
        CHECK(!ParseCredentialRef(badRef, cr) && !ValidateCredentialRef(badRef).empty());
    CHECK(!IsManagerRef("vault:web_pw") && !IsManagerRef("cred:x") && !IsManagerRef(""));
    {
        std::string unread;
        CHECK(!ReadCredentialRef("bw:3f2a-11", unread) && unread.empty());
    }
    h.passwordFrom = "bw:3f2a-11";  // read through the SSH plugin's askpass broker
    CHECK(ValidateHost(h).empty());
    h.passwordFrom.clear();
    std::string nothing;
    CHECK(!ReadCredentialRef("cred:Termi-nous test entry that is not there 7f3a", nothing) && nothing.empty());

    Json root;
    CHECK(Json::Parse(R"({"hosts": [
        {"name": "Switch", "protocol": "telnet", "host": "10.0.0.2"},
        {"name": "Web", "host": "web", "user": "me", "port": 2200},
        {"name": "Web", "host": "other"},
        {"name": "Evil", "host": "-oProxyCommand=calc"},
        {"name": "Odd", "protocol": "gopher", "host": "x"}]})", root));
    std::vector<std::string> warnings;
    SshSettings s = LoadSshSettings(root["hosts"], Json(), &warnings);
    CHECK(s.hosts.size() == 1 && warnings.size() == 3);
    CHECK(s.hosts.size() == 1 && s.hosts[0].name == "Web" && s.hosts[0].port == 2200 && s.hosts[0].user == "me");
    const Json kept = HostsToJson(s.hosts, root["hosts"]);
    CHECK(kept.size() == 2 && kept.at(0)["name"].asString() == "Web" && kept.at(1)["name"].asString() == "Switch" &&
          kept.at(1)["protocol"].asString() == "telnet");

    Json arr = Json::MakeArray();
    for (const auto& host : s.hosts) arr.push(HostToJson(host));
    CHECK(LoadSshSettings(arr, Json(), nullptr).hosts == s.hosts);
    // The core leaves them all to the plugin.
    CHECK(ParseSettings(root).warnings.empty());

    // ~/.ssh/config: the hosts it names, without patterns.
    const auto aliases = SshConfigHosts("Host web db\n  HostName 10.0.0.1\n\nhost *.corp !x jump\nHost web\nMatch all\n");
    CHECK((aliases == std::vector<std::string>{"web", "db", "jump"}));
    // As ssh splits lines: "Host=x", "Host = x", quotes, CRLF, tabs and comments; names unsafe on a command line left out.
    const auto more = SshConfigHosts("Host=firewall\r\n  User root\r\nHOST = homeassistant\r\n\tHost\t\"un raid\" nas\r\n"
                                     "# Host commented\r\nHost -oProxyCommand=calc bad\"q ok\r\nHostName notahost\r\n");
    CHECK((more == std::vector<std::string>{"firewall", "homeassistant", "nas", "ok"}));
    const auto includes = SshConfigIncludes("Include config.d/*\r\ninclude = ~/.ssh/work \"my hosts\"\r\n# Include no\r\n");
    CHECK((includes == std::vector<std::string>{"config.d/*", "~/.ssh/work", "my hosts"}));
}


static void TestSerialPresets() {
    SerialPreset p;
    p.name = "Switch console";
    p.serial.baudRate = 9600;
    CHECK(ValidateSerial(p).empty() && p.serial.port.empty());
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

    // The plugin's list, then profiles written by hand as earlier versions allowed; the core leaves those alone.
    Json root;
    CHECK(Json::Parse(R"({"serialPorts": [
        {"name": "Console", "baudRate": 9600, "stopBits": 2, "parity": "Odd", "localEcho": true, "newline": "crlf"},
        {"name": "Fixed", "port": "COM7"},
        {"name": "Fixed"},
        {"name": "Bad", "port": "..\\..\\file"}],
        "profiles": [{"name": "Serial COM1", "type": "serial", "serial": {"port": "COM1", "baudRate": 115200}},
                     {"name": "Python", "commandline": "python.exe"}]})", root));
    std::vector<std::string> warnings;
    const auto presets = LoadSerialPresets(root, &warnings);
    CHECK(presets.size() == 3 && warnings.size() == 2);
    CHECK(presets.size() == 3 && presets[0].name == "Console" && presets[0].serial.port.empty() &&
          presets[0].serial.parity == "odd" && presets[0].serial.stopBits == "2" && presets[0].serial.newline == "crlf" &&
          presets[0].serial.localEcho);
    CHECK(presets.size() == 3 && presets[1].serial.port == "COM7" && presets[2].name == "Serial COM1" &&
          presets[2].serial.port == "COM1");
    Settings s = ParseSettings(root);
    CHECK(s.FindProfile("Python") && !s.FindProfile("Serial COM1"));
    Json arr = Json::MakeArray(), again = Json::MakeObject();
    for (const auto& preset : presets) arr.push(SerialToJson(preset));
    again.set("serialPorts", arr);
    CHECK(LoadSerialPresets(again) == presets);

    // A plugin profile that asks which port: named after it, and the port chosen kept with the workspace.
    Profile ask;
    ask.name = "Serial: Switch console";
    ask.kind = "serial";
    ask.section = "Serial";
    ask.plugin = "serial";
    ask.sessionName = "Switch console";
    ask.chooseVariant = true;
    CHECK(SectionNameFor(ask) == "Serial" && ConnectionName(ask) == "Switch console");
    ask.variant = "COM3";
    CHECK(ConnectionName(ask) == "Switch console - COM3");
    auto leafJson = [](const Profile& profile) {
        auto tab = std::make_unique<Tab>();
        tab->root = std::make_unique<SplitNode>();
        tab->root->pane = std::make_shared<PaneSession>(1, profile, 80, 24, 100, std::vector<Trigger>{}, "");
        std::vector<std::unique_ptr<Tab>> tabs;
        tabs.push_back(std::move(tab));
        return SerializeWorkspace(tabs, 0)["tabs"].at(0)["tree"]["variant"].asString();
    };
    Profile fixed = ask;
    fixed.variant.clear();
    fixed.chooseVariant = false;
    CHECK(leafJson(ask) == "COM3" && leafJson(fixed).empty());
}

// The bytes of `s` in a heap block of exactly their size, so that a read one past the end is caught by the debug
// heap or AddressSanitizer (a std::string has room for its NUL, and more, after them).
static std::unique_ptr<unsigned char[]> ExactBytes(const std::string& s) {
    auto p = std::make_unique<unsigned char[]>(s.size() ? s.size() : 1);
    if (!s.empty()) std::memcpy(p.get(), s.data(), s.size());
    return p;
}

// A minimal PE header: MZ, e_lfanew = `peOff`, and at peOff "PE\0\0" with `machine`, in `size` bytes.
static std::string MakePe(size_t size, uint32_t peOff, uint16_t machine = 0x8664) {
    std::string s(size, '\0');
    if (size >= 2) s[0] = 'M', s[1] = 'Z';
    if (size >= 0x40)
        for (int i = 0; i < 4; ++i) s[0x3C + i] = static_cast<char>((peOff >> (8 * i)) & 0xFF);
    if (static_cast<uint64_t>(peOff) + 6 <= size) {
        s[peOff] = 'P', s[peOff + 1] = 'E';
        s[peOff + 4] = static_cast<char>(machine & 0xFF), s[peOff + 5] = static_cast<char>(machine >> 8);
    }
    return s;
}

// IsValidWindowsPe, StubHint and ExtractCmdTargetExes at their edges: sizes one short or exact, offsets that would
// overflow, text that never ends, and input far larger than a real shim.
static void TestAgentStubsEdges() {
    using namespace tn::agents;
    auto pe = [](const std::string& s) { return IsValidWindowsPe(ExactBytes(s).get(), s.size()); };
    auto hint = [](const std::string& s) { return StubHint(ExactBytes(s).get(), s.size()); };

    // The smallest valid one: the header at 64, its 24 bytes ending exactly at the end.
    CHECK(pe(MakePe(88, 64)));
    CHECK(!pe(MakePe(87, 64)));                 // one byte short of the 24
    CHECK(pe(MakePe(200, 200 - 24)));          // header ending at the last byte
    CHECK(!pe(MakePe(200, 200 - 23)));         // one past
    CHECK(!pe(MakePe(200, 0x3C)));             // pointing back into the DOS header
    CHECK(!pe(MakePe(200, 0)));
    CHECK(!pe(MakePe(200, 0xFFFFFFFFu)));      // would wrap 32-bit arithmetic
    CHECK(!pe(MakePe(200, 0xFFFFFFE8u)));      // + 24 == 2^32
    CHECK(!pe(MakePe(200, 0x80000000u)));
    CHECK(pe(MakePe(200, 64, 0x01C4)));        // ARMNT
    CHECK(!pe(MakePe(200, 64, 0x0200)));       // IA-64: not one that runs here
    CHECK(!pe(MakePe(200, 64, 0x0000)));
    CHECK(!pe(MakePe(63, 0)));                 // shorter than a DOS header
    CHECK(!pe(std::string("MZ")));
    CHECK(!pe(std::string(64, '\0')));
    CHECK(!pe(std::string("\x7f" "ELF") + std::string(200, '\0')));
    {
        std::string ne = MakePe(200, 64);
        ne[64] = 'N', ne[65] = 'E';
        CHECK(!pe(ne));
        std::string pe1 = MakePe(200, 64);
        pe1[66] = 1;  // "PE\1\0"
        CHECK(!pe(pe1));
    }
    CHECK(!IsValidWindowsPe(nullptr, 4096));
    {
        const std::string ok = MakePe(88, 64);
        CHECK(!IsValidWindowsPe(reinterpret_cast<const unsigned char*>(ok.data()), 0));
    }

    // StubHint: the first line of readable text, trimmed and cut short, and nothing for binaries.
    CHECK(hint("").empty() && StubHint(nullptr, 100).empty());
    CHECK(hint("\r\n\r\n  Not installed  \r\nmore") == "Not installed");
    CHECK(hint("#!/bin/sh\necho hi\n").empty());
    CHECK(hint("echo 'single quoted' >&2") == "single quoted");
    CHECK(hint("ECHO plain words") == "plain words");
    CHECK(hint("echo \"") == "\"");           // a lone quote: no crash, nothing removed
    CHECK(hint("echo \"\"").empty());
    CHECK(hint("echo") == "echo" && hint("echo ") == "echo");
    CHECK(hint("echo  >&2").empty());
    CHECK(hint("MZ\x90\x00\x03").empty());
    CHECK(hint("caf\xC3\xA9 not ascii").empty());
    CHECK(hint("tab\there").empty());          // control characters mean binary
    CHECK(hint(std::string(300, 'a')) == std::string(120, 'a'));
    CHECK(hint(std::string(256, ' ') + "x").empty());        // the line starts past what is looked at
    CHECK(hint(std::string(255, ' ') + "x") == "x");         // the last byte looked at
    CHECK(hint(std::string(250, ' ') + "abcdef") == "abcdef");  // ends exactly at 256
    CHECK(hint(std::string(256, '\n')).empty());
    CHECK(hint(std::string(200, 'b') + std::string(1, '\x01')).empty());  // a control byte anywhere looked at
    CHECK(hint(std::string(256, 'c') + "\x01").size() == 120);  // binary only past 256: not looked at
    CHECK(hint("\x7f").empty() && hint("~").size() == 1);

    // ExtractCmdTargetExes: macros, separators, roots and names.
    const std::string dir = "C:\\npm";
    using V = std::vector<std::string>;
    CHECK(ExtractCmdTargetExes("", dir).empty());
    CHECK(ExtractCmdTargetExes("\"", dir).empty());
    CHECK(ExtractCmdTargetExes("\"C:\\a.exe\" \"unterminated", dir) == V{"C:\\a.exe"});
    CHECK(ExtractCmdTargetExes("\"%~dp0claude.exe\" %*", dir) == V{"C:\\npm\\claude.exe"});
    CHECK(ExtractCmdTargetExes("\"%DP0%\\x.EXE\"", dir) == V{"C:\\npm\\x.EXE"});
    CHECK(ExtractCmdTargetExes("%~DP0x.exe", dir) == V{"C:\\npm\\x.exe"});
    CHECK(ExtractCmdTargetExes("\"%dp0%/sub//x.exe\"", dir) == V{"C:\\npm\\sub\\x.exe"});
    CHECK(ExtractCmdTargetExes("\"%dp0%\\x.exe\"", "C:\\npm\\\\//") == V{"C:\\npm\\x.exe"});
    CHECK(ExtractCmdTargetExes("\"%dp0%\\x.exe\"", "").empty());  // nothing to resolve against: relative, left out
    CHECK(ExtractCmdTargetExes("x.exe relative\\y.exe .exe a.ex", dir).empty());
    CHECK(ExtractCmdTargetExes("\\\\srv\\share\\\\a.exe", dir) == V{"\\\\srv\\share\\a.exe"});
    CHECK(ExtractCmdTargetExes("C:\\a.exe c:\\A.exe C:\\a.exe", dir) == V({"C:\\a.exe", "c:\\A.exe"}));
    CHECK(ExtractCmdTargetExes("C:\\x\\NODE.EXE C:\\x\\Cmd.exe C:\\x\\pwsh.exe C:\\x\\powershell.exe", dir).empty());
    CHECK(ExtractCmdTargetExes("C:\\a.exe%dp0%", dir).empty());
    CHECK(ExtractCmdTargetExes("\"C:\\Program Files\\A b\\a.exe\"\t\"D:\\b.exe\"\r\n", dir) ==
          V({"C:\\Program Files\\A b\\a.exe", "D:\\b.exe"}));
    CHECK(ExtractCmdTargetExes("C:\\a\"C:\\b.exe\"", dir) == V{"C:\\b.exe"});
    // A folder that itself looks like the macro is put in once, not over and over.
    CHECK(ExtractCmdTargetExes("\"%dp0%\\x.exe\"", "C:\\%dp0%") == V{"C:\\%dp0%\\x.exe"});
    CHECK(ExtractCmdTargetExes("%dp0%%dp0%x.exe", "C:\\d") == V{"C:\\d\\C:\\d\\x.exe"});
    {
        // Large and hostile: a megabyte of quotes, macros and separators, and a 70 000-character path.
        std::string big;
        for (int i = 0; i < 40000; ++i) big += (i % 3 == 0) ? "\"%dp0%\\" : (i % 3 == 1) ? "x.exe\" " : "%~dp0\t\r\n";
        const auto t0 = std::chrono::steady_clock::now();
        const auto many = ExtractCmdTargetExes(big, dir);
        CHECK(many.size() <= 2);
        CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(10));
        const std::string longPath = "C:\\" + std::string(70000, 'q') + ".exe";
        CHECK(ExtractCmdTargetExes("\"" + longPath + "\"", dir) == V{longPath});
        CHECK(ExtractCmdTargetExes(std::string(100000, '"'), dir).empty());
        CHECK(ExtractCmdTargetExes(std::string("\0C:\\a.exe\0", 11), dir).size() <= 1);
    }
}

// The local models the AI Agents tab offers: Ollama's names from its manifests' paths, and llama.cpp's .gguf files.
static void TestCustomAgents() {
    using namespace tn::agents;
    // Tidied: spaces at the ends, quotes around a path, options on one line.
    CustomAgent a{"", "  My Tool ", " \"C:\\Tools\\my tool.exe\" ", " --alpha 1\r\n--beta ", true};
    CHECK(CheckCustomAgent(a, {}).empty());
    CHECK(a.name == "My Tool" && a.path == "C:\\Tools\\my tool.exe" && a.options == "--alpha 1  --beta");
    // A name on the PATH, with or without its extension; scripts; %VARIABLES% (expanded when it is run).
    for (const char* path : {"aider", "aider.exe", "tool.CMD", "x.bat", "y.com", "%USERPROFILE%\\bin\\z.exe", "C:\\a.b\\tool"}) {
        CustomAgent p{"", "N", path, "", true};
        CHECK(CheckCustomAgent(p, {}).empty());
    }
    // What is refused, and why.
    auto problem = [](CustomAgent c, const std::vector<CustomAgent>& others = {}) { return CheckCustomAgent(c, others); };
    CHECK(problem({"", "  ", "x.exe", "", true}).find("name") != std::string::npos);
    CHECK(!problem({"", std::string(65, 'n'), "x.exe", "", true}).empty());
    CHECK(!problem({"", "a\x01" "b", "x.exe", "", true}).empty());
    CHECK(problem({"", "N", "", "", true}).find("path") != std::string::npos);
    CHECK(problem({"", "N", "\"\"", "", true}).find("path") != std::string::npos);
    CHECK(problem({"", "N", "C:\\a\"b.exe", "", true}).find("quotes") != std::string::npos);
    CHECK(problem({"", "N", "C:\\a\x07.exe", "", true}).find("control") != std::string::npos);
    CHECK(problem({"", "N", "tool.ps1", "", true}).find("program") != std::string::npos);
    CHECK(problem({"", "N", "notes.txt", "", true}).find("program") != std::string::npos);
    CHECK(problem({"", "N", std::string(1100, 'p') + ".exe", "", true}).find("long") != std::string::npos);
    CHECK(problem({"", "N", "x.exe", "a\x01", true}).find("ptions") != std::string::npos);
    CHECK(problem({"", "N", "x.exe", std::string(5000, 'o'), true}).find("ptions") != std::string::npos);
    // Names: not two the same (in any case), nor one Termi-nous finds itself; renaming one keeps its own name free.
    const std::vector<CustomAgent> mine{{"my-tool", "My Tool", "x.exe", "", true}};
    CHECK(problem({"", "my TOOL", "y.exe", "", true}, mine).find("already") != std::string::npos);
    CHECK(problem({"my-tool", "my TOOL", "y.exe", "", true}, mine).empty());
    CHECK(problem({"", "claude code", "y.exe", "", true}).find("finds itself") != std::string::npos);
    // Ids: from the name, kept apart from those taken.
    CHECK(NewCustomAgentId("My Tool", {}) == "my-tool");
    CHECK(NewCustomAgentId("My Tool", {"my-tool", "my-tool-2"}) == "my-tool-3");
    CHECK(NewCustomAgentId("  --Über!! Agent 2 ", {}) == "ber-agent-2");
    CHECK(NewCustomAgentId("!!!", {}) == "agent" && NewCustomAgentId("", {"agent"}) == "agent-2");
    CHECK(NewCustomAgentId(std::string(50, 'a') + " b", {}).size() == 32);
    CHECK(IsCustomAgentId("my-tool-3") && !IsCustomAgentId("") && !IsCustomAgentId("My") &&
          !IsCustomAgentId("a:b") && !IsCustomAgentId(std::string(41, 'a')));
    bool ext = true;
    CHECK(IsRunnableFile("C:\\x\\A.EXE") && IsRunnableFile("a.cmd") && !IsRunnableFile("a.ps1") &&
          !IsRunnableFile("C:\\a.b\\tool", &ext) && !ext && !IsRunnableFile("tool.", &ext) && !ext);
    // Its command line: program and options, then its flags.
    CHECK(ComposeCommandLine(ComposeCommandLine("\"C:\\t\\tool.exe\"", "--alpha 1", ""), "--verbose", "") ==
          "\"C:\\t\\tool.exe\" --alpha 1 --verbose");
    CHECK(ComposeCommandLine(ComposeCommandLine("cmd.exe /d /s /c \"\"C:\\t\\tool.cmd\"", "--alpha", ""), "", "\"") ==
          "cmd.exe /d /s /c \"\"C:\\t\\tool.cmd\" --alpha\"");
}

static void TestLocalModelNames() {
    using namespace tn::agents;
    // Ollama: its own library, someone's, and another registry's (Hugging Face's).
    CHECK(OllamaModelName("registry.ollama.ai/library/qwen2.5/0.5b") == "qwen2.5:0.5b");
    CHECK(OllamaModelName("registry.ollama.ai\\library\\llama3.2\\latest") == "llama3.2:latest");
    CHECK(OllamaModelName("REGISTRY.OLLAMA.AI/library/x/latest") == "x:latest");
    CHECK(OllamaModelName("registry.ollama.ai/someone/coder/7b-q4_K_M") == "someone/coder:7b-q4_K_M");
    CHECK(OllamaModelName("hf.co/bartowski/Llama-3.2-1B-Instruct-GGUF/Q4_K_M") ==
          "hf.co/bartowski/Llama-3.2-1B-Instruct-GGUF:Q4_K_M");
    // Not one: too few or too many parts, or what can't be a name (and mustn't reach a command line).
    CHECK(OllamaModelName("").empty());
    CHECK(OllamaModelName("registry.ollama.ai/library/qwen2.5").empty());
    CHECK(OllamaModelName("a/b/c/d/e").empty());
    CHECK(OllamaModelName("registry.ollama.ai/library/x/la test").empty());
    CHECK(OllamaModelName("registry.ollama.ai/library/x/a&calc").empty());
    CHECK(OllamaModelName("registry.ollama.ai/library/x/\"q\"").empty());
    CHECK(OllamaModelName("registry.ollama.ai/library/../latest").empty());
    CHECK(OllamaModelName("registry.ollama.ai/library/-x/latest").empty());
    CHECK(OllamaModelName("registry.ollama.ai/library/" + std::string(200, 'a') + "/latest").empty());
    CHECK(OllamaModelName("//registry.ollama.ai//library/x/latest/") == "x:latest");  // empty parts ignored
    // llama.cpp: a model, the first of a split one, not its other parts, nor a vision projector.
    CHECK(IsChatGguf("Qwen3-0.6B-Q8_0.gguf") && GgufModelName("Qwen3-0.6B-Q8_0.gguf") == "Qwen3-0.6B-Q8_0");
    CHECK(IsChatGguf("model.GGUF") && GgufModelName("model.GGUF") == "model");
    CHECK(IsChatGguf("Qwen4-35B-A3B-UD-Q4_K_M-00001-of-00002.gguf") &&
          GgufModelName("Qwen4-35B-A3B-UD-Q4_K_M-00001-of-00002.gguf") == "Qwen4-35B-A3B-UD-Q4_K_M");
    CHECK(!IsChatGguf("Qwen4-35B-A3B-UD-Q4_K_M-00002-of-00002.gguf"));
    CHECK(!IsChatGguf("mmproj-BF16.gguf") && !IsChatGguf("gemma-3-MMPROJ-f16.gguf"));
    CHECK(!IsChatGguf("model.bin") && !IsChatGguf(".gguf") && !IsChatGguf("gguf") && !IsChatGguf(""));
    CHECK(IsChatGguf("x-0001-of-0002.gguf"));  // not llama.cpp's split numbering: a name like any other
    CHECK(GgufModelName("x-0001-of-0002.gguf") == "x-0001-of-0002");
    CHECK(IsChatGguf("x-0000a-of-00002.gguf") && GgufModelName("x-0000a-of-00002.gguf") == "x-0000a-of-00002");
    CHECK(GgufModelName("-00001-of-00002.gguf") == "-00001-of-00002");  // nothing before the number: kept whole

    // Flags of your own, put where they go: after a program's default arguments, inside cmd's or bash's quotes.
    CHECK(CleanFlags("  -c 16384\t--jinja\r\n") == "-c 16384 --jinja" && CleanFlags(" \t\r\n").empty() && CleanFlags("").empty());
    CHECK(ComposeCommandLine("wsl.exe -d Ubuntu -- bash -lic \"exec claude", "--name \"a b\"", "\"") ==
          "wsl.exe -d Ubuntu -- bash -lic \"exec claude --name \\\"a b\\\"\"");
    CHECK(ComposeCommandLine("\"C:\\l\\llama-server.exe\" -m \"m.gguf\" --port 8080", "--port 9000 -c 8192", "") ==
          "\"C:\\l\\llama-server.exe\" -m \"m.gguf\" --port 8080 --port 9000 -c 8192");  // the last --port wins
    CHECK(ComposeCommandLine("cmd.exe /d /s /c \"\"C:\\npm\\claude.cmd\"", "--model opus", "\"") ==
          "cmd.exe /d /s /c \"\"C:\\npm\\claude.cmd\" --model opus\"");
    CHECK(ComposeCommandLine("wsl.exe -d Ubuntu -- bash -lic \"exec claude", " --continue ", "\"") ==
          "wsl.exe -d Ubuntu -- bash -lic \"exec claude --continue\"");
    CHECK(ComposeCommandLine("\"ollama.exe\" run qwen2.5:0.5b", "", "") == "\"ollama.exe\" run qwen2.5:0.5b");
    // A model's whole command line, saved before models had only flags: what follows the model becomes its flags.
    const std::string gguf = "C:\\m\\a.gguf";
    std::string kept = "?";
    CHECK(FlagsAfterModel("C:\\l\\llama-server.exe -m \"C:\\m\\a.gguf\"", gguf, kept) && kept.empty());
    CHECK(FlagsAfterModel("\"C:\\l\\llama-server.exe\" -m \"C:\\m\\a.gguf\" --port 8080  --jinja ", gguf, kept) && kept == "--port 8080  --jinja");
    CHECK(FlagsAfterModel("llama-cli -m C:\\m\\a.gguf -c 4096", gguf, kept) && kept == "-c 4096");
    CHECK(FlagsAfterModel("\"C:\\x\\ollama.exe\" run qwen2.5:0.5b --verbose", "run qwen2.5:0.5b", kept) && kept == "--verbose");
    kept = "?";
    CHECK(!FlagsAfterModel("llama-cli -c 4096 -m C:\\m\\a.gguf", gguf, kept));             // flags before it
    CHECK(!FlagsAfterModel("ollama run qwen2.5:0.5b-fp16", "run qwen2.5:0.5b", kept));    // another model
    CHECK(!FlagsAfterModel("something else", gguf, kept) && !FlagsAfterModel("x", "", kept) && kept == "?");
    CHECK(ComposeCommandLine("x", "\n\n", "\"") == "x\"");  // only line breaks: no flags, no stray space
}

// CheckPeExecutable and ValidateAgentCandidate with real files: this program, hand-made headers, text stubs, shims.
static void TestAgentFiles() {
    using namespace tn::agents;
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "tn_agent_files";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir / "node_modules" / "pkg" / "bin", ec);
    auto write = [](const fs::path& p, const std::string& bytes) {
        std::ofstream(p, std::ios::binary).write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    };
    std::string reason, broken;

    // This test program is a real one.
    wchar_t self[MAX_PATH] = L"";
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    CHECK(CheckPeExecutable(self, reason) && reason.empty());
    CHECK(ValidateAgentCandidate(self, fs::path(self).parent_path().wstring(), broken, reason) && broken.empty());

    // Hand-made headers: within the first 4 KB, past it (read by seeking), past the end, and absurd.
    write(dir / "small.exe", MakePe(88, 64));
    CHECK(CheckPeExecutable((dir / "small.exe").wstring(), reason));
    write(dir / "far.exe", MakePe(5000 + 24, 5000));
    CHECK(CheckPeExecutable((dir / "far.exe").wstring(), reason));
    write(dir / "edge.exe", MakePe(4096, 4096 - 24));
    CHECK(CheckPeExecutable((dir / "edge.exe").wstring(), reason));
    write(dir / "straddle.exe", MakePe(4200, 4096 - 10));  // header split across the first read
    CHECK(CheckPeExecutable((dir / "straddle.exe").wstring(), reason));
    {
        std::string cut = MakePe(5000 + 24, 5000);
        cut.resize(5000 + 23);  // the header one byte short of the end of the file
        write(dir / "cut.exe", cut);
        CHECK(!CheckPeExecutable((dir / "cut.exe").wstring(), reason) && !reason.empty());
    }
    write(dir / "beyond.exe", MakePe(200, 100000));
    CHECK(!CheckPeExecutable((dir / "beyond.exe").wstring(), reason));
    write(dir / "wrap.exe", MakePe(200, 0xFFFFFFF0u));
    CHECK(!CheckPeExecutable((dir / "wrap.exe").wstring(), reason));
    write(dir / "far-ne.exe", [] {
        std::string s = MakePe(5000 + 24, 5000);
        s[5000] = 'N', s[5001] = 'E';
        return s;
    }());
    CHECK(!CheckPeExecutable((dir / "far-ne.exe").wstring(), reason) &&
          reason == "Not a valid 32/64-bit Windows executable");
    write(dir / "far-ia64.exe", MakePe(5000 + 24, 5000, 0x0200));
    CHECK(!CheckPeExecutable((dir / "far-ia64.exe").wstring(), reason));

    // npm's placeholder: a text file named .exe, with what it says given as the reason.
    write(dir / "stub.exe", "echo \"Error: claude native binary not installed.\" >&2\nexit 1\n");
    CHECK(!CheckPeExecutable((dir / "stub.exe").wstring(), reason) &&
          reason == "Invalid executable stub (Error: claude native binary not installed.)");
    write(dir / "empty.exe", "");
    CHECK(!CheckPeExecutable((dir / "empty.exe").wstring(), reason) &&
          reason == "Not a valid 32/64-bit Windows executable");
    write(dir / "mz.exe", "MZ");
    CHECK(!CheckPeExecutable((dir / "mz.exe").wstring(), reason));
    write(dir / "big-text.exe", std::string(10000, 'A'));
    CHECK(!CheckPeExecutable((dir / "big-text.exe").wstring(), reason) &&
          reason == "Invalid executable stub (" + std::string(120, 'A') + ")");
    fs::create_directories(dir / "folder.exe", ec);
    CHECK(!CheckPeExecutable((dir / "folder.exe").wstring(), reason));
    CHECK(!CheckPeExecutable((dir / "missing.exe").wstring(), reason) && reason == "Not found");
    CHECK(!CheckPeExecutable(L"", reason));
    CHECK(!CheckPeExecutable(std::wstring(40000, L'q') + L".exe", reason));
    // A file open by someone else for writing is still read.
    {
        HANDLE held = CreateFileW((dir / "small.exe").c_str(), GENERIC_READ | GENERIC_WRITE,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        CHECK(held != INVALID_HANDLE_VALUE && CheckPeExecutable((dir / "small.exe").wstring(), reason));
        if (held != INVALID_HANDLE_VALUE) CloseHandle(held);
    }
    // An App Execution Alias (a reparse point Windows won't open as a file), if this computer has one.
    if (wchar_t local[MAX_PATH] = L""; GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH)) {
        for (const char* alias : {"winget.exe", "wt.exe", "python.exe"}) {
            const fs::path p = fs::path(local) / "Microsoft" / "WindowsApps" / alias;
            if (!fs::exists(fs::symlink_status(p, ec))) continue;
            CHECK(CheckPeExecutable(p.wstring(), reason));
            break;
        }
    }

    // As an agent: an .exe stub is broken, named by its path; other kinds of file aren't looked into.
    CHECK(!ValidateAgentCandidate((dir / "stub.exe").wstring(), dir.wstring(), broken, reason) &&
          broken == (dir / "stub.exe").string() && reason.find("not installed") != std::string::npos);
    CHECK(ValidateAgentCandidate((dir / "small.exe").wstring(), dir.wstring(), broken, reason) && broken.empty() &&
          reason.empty());
    CHECK(ValidateAgentCandidate((dir / "nothing.ps1").wstring(), dir.wstring(), broken, reason));
    CHECK(ValidateAgentCandidate(L"", L"", broken, reason) && broken.empty());

    // npm shims: pointing at a stub (broken), a real program (fine), one not there (fine), and node with a script.
    const fs::path bin = dir / "node_modules" / "pkg" / "bin";
    const std::string shim = "@ECHO off\r\nSET dp0=%~dp0\r\n\"%dp0%\\node_modules\\pkg\\bin\\agent.exe\" %*\r\n";
    write(dir / "agent.cmd", shim);
    write(bin / "agent.exe", "echo \"Error: agent native binary not installed.\" >&2\n");
    CHECK(!ValidateAgentCandidate((dir / "agent.cmd").wstring(), dir.wstring(), broken, reason) &&
          broken == (bin / "agent.exe").string() &&
          reason == "Invalid executable stub (Error: agent native binary not installed.)");
    // With a slash at the end of the folder, as a PATH entry may have.
    CHECK(!ValidateAgentCandidate((dir / "agent.cmd").wstring(), dir.wstring() + L"\\", broken, reason) &&
          broken == (bin / "agent.exe").string());
    write(dir / "agent.bat", shim);
    CHECK(!ValidateAgentCandidate((dir / "agent.bat").wstring(), dir.wstring(), broken, reason));
    write(bin / "agent.exe", MakePe(1024, 128));
    CHECK(ValidateAgentCandidate((dir / "agent.cmd").wstring(), dir.wstring(), broken, reason) && broken.empty() &&
          reason.empty());
    fs::remove(bin / "agent.exe", ec);
    CHECK(ValidateAgentCandidate((dir / "agent.cmd").wstring(), dir.wstring(), broken, reason) && broken.empty());
    write(dir / "node.exe", "not a program");
    write(dir / "js.cmd", "\"%dp0%\\node.exe\" \"%dp0%\\node_modules\\pkg\\cli.js\" %*\r\n");
    CHECK(ValidateAgentCandidate((dir / "js.cmd").wstring(), dir.wstring(), broken, reason));
    write(dir / "blank.cmd", "");
    CHECK(ValidateAgentCandidate((dir / "blank.cmd").wstring(), dir.wstring(), broken, reason));
    CHECK(ValidateAgentCandidate((dir / "gone.cmd").wstring(), dir.wstring(), broken, reason));
    // A shim bigger than what is read: the reference past 8 KB isn't seen, and nothing is read past the buffer.
    write(bin / "agent.exe", "stub");
    write(dir / "long.cmd", std::string(8192, ' ') + "\"%dp0%\\node_modules\\pkg\\bin\\agent.exe\"");
    CHECK(ValidateAgentCandidate((dir / "long.cmd").wstring(), dir.wstring(), broken, reason));
    const std::string ref = "\"%dp0%\\node_modules\\pkg\\bin\\agent.exe\"";
    write(dir / "edge.cmd", std::string(8192 - ref.size(), ' ') + ref);  // ending at the last byte read
    CHECK(!ValidateAgentCandidate((dir / "edge.cmd").wstring(), dir.wstring(), broken, reason));
    // The first of several targets that is broken is the one named.
    write(dir / "two.cmd", "\"%dp0%\\small.exe\" \"%dp0%\\stub.exe\" \"%dp0%\\empty.exe\"");
    CHECK(!ValidateAgentCandidate((dir / "two.cmd").wstring(), dir.wstring(), broken, reason) &&
          broken == (dir / "stub.exe").string());

    fs::remove_all(dir, ec);
}

static void TestAgents() {
    using namespace tn::agents;
    CHECK(KnownAgents().size() == 17 && FindAgent("claude") && FindAgent("codex") && FindAgent("openclaw") &&
          FindAgent("goose") && FindAgent("openhands") && FindAgent("crush") && FindAgent("amp") &&
          FindAgent("kimi") && FindAgent("qwen") && FindAgent("deepseek") && !FindAgent("nonsense"));
    CHECK(FindAgent("omniroute") && std::string(FindAgent("omniroute")->command) == "omniroute" &&
          ParseProbe("tn-agent:omniroute\n") == std::vector<std::string>{"omniroute"});
    CHECK(FindAgent("antigravity") && std::string(FindAgent("antigravity")->command) == "agy" &&
          WslProbeCommand().find(" agy ") != std::string::npos &&
          ParseProbe("tn-agent:agy\n") == std::vector<std::string>{"antigravity"});
    CHECK(std::string(FindAgent("openclaw")->command) == "openclaw" &&
          WslProbeCommand().find(" openclaw ") != std::string::npos &&
          ParseProbe("tn-agent:openclaw\n") == std::vector<std::string>{"openclaw"});
    CHECK(std::string(FindAgent("codex")->command) == "codex" &&
          WslProbeCommand().find(" codex ") != std::string::npos &&
          ParseProbe("tn-agent:codex\n") == std::vector<std::string>{"codex"});
    CHECK(std::string(FindAgent("deepseek")->command) == "deepseek" &&
          WslProbeCommand().find("deepseek") != std::string::npos &&
          ParseProbe("tn-agent:deepseek\n") == std::vector<std::string>{"deepseek"});
    // Where a terminal says it is, as a Windows folder to start in.
    CHECK(WindowsFolder("C:\\work\\app", "") == "C:\\work\\app");
    CHECK(WindowsFolder("/C:/work/my%20app", "") == "C:\\work\\my app");
    CHECK(WindowsFolder("/mnt/d/src/x", "Ubuntu") == "D:\\src\\x");
    CHECK(WindowsFolder("/mnt/c", "") == "C:\\");
    CHECK(WindowsFolder("/home/me/proj", "Ubuntu") == "\\\\wsl.localhost\\Ubuntu\\home\\me\\proj");
    CHECK(WindowsFolder("/home/me/proj", "").empty());
    // Not a share on another computer, which only looking at would sign in to.
    CHECK(WindowsFolder("\\\\server\\share", "").empty() && WindowsFolder("%5C%5Cserver\\share", "Ubuntu").empty());
    CHECK(WindowsFolder("\\\\wsl.localhost\\Ubuntu\\home", "") == "\\\\wsl.localhost\\Ubuntu\\home");
    CHECK(WindowsFolder("C:\\a%0Ab", "").empty() && WindowsFolder("C:\\a%00b", "").empty());
    CHECK(WindowsFolder("", "Ubuntu").empty() && WindowsFolder("relative", "").empty());
    CHECK(DistroOf("wsl.exe -d Ubuntu-24.04 --cd ~") == "Ubuntu-24.04");
    CHECK(DistroOf("wsl.exe --distribution \"Fedora\"") == "Fedora" && DistroOf("cmd.exe").empty());
    // What looking in WSL prints, with a login shell's chatter around it.
    CHECK(WslProbeCommand().find("command -v") != std::string::npos && WslProbeCommand().find("/mnt/*") != std::string::npos);
    CHECK(WslProbeCommand().find('\'') == std::string::npos);  // it goes inside single quotes
    CHECK((ParseProbe("Welcome!\r\ntn-agent:claude\r\ntn-agent:aider\ntn-agent:claude\ntn-agent:vim\n") ==
           std::vector<std::string>{"claude", "aider"}));
    CHECK(ParseProbe("").empty());
    // Recent folders: latest first, without repeats (whatever their case), and not too many.
    auto recent = Remember({"C:\\a", "C:\\b"}, "c:\\B");
    CHECK((recent == std::vector<std::string>{"c:\\B", "C:\\a"}));
    for (int i = 0; i < 20; ++i) recent = Remember(recent, "C:\\f" + std::to_string(i));
    CHECK(recent.size() == 8 && recent.front() == "C:\\f19");
    CHECK(Remember(recent, "").size() == 8);

    // PE header validation & npm .cmd shim target extraction (guards against non-PE stub .exe files).
    {
        unsigned char pe64[128] = {};
        pe64[0] = 'M'; pe64[1] = 'Z';
        pe64[0x3C] = 0x40;
        pe64[0x40] = 'P'; pe64[0x41] = 'E'; pe64[0x42] = 0; pe64[0x43] = 0;
        pe64[0x44] = 0x64; pe64[0x45] = 0x86;  // IMAGE_FILE_MACHINE_AMD64
        CHECK(IsValidWindowsPe(pe64, sizeof(pe64)));
        pe64[0x44] = 0x4C; pe64[0x45] = 0x01;  // IMAGE_FILE_MACHINE_I386
        CHECK(IsValidWindowsPe(pe64, sizeof(pe64)));
        pe64[0x44] = 0x64; pe64[0x45] = 0xAA;  // IMAGE_FILE_MACHINE_ARM64
        CHECK(IsValidWindowsPe(pe64, sizeof(pe64)));
        pe64[0x40] = 'N'; pe64[0x41] = 'E';    // 16-bit NE binary must fail
        CHECK(!IsValidWindowsPe(pe64, sizeof(pe64)));

        const std::string stub = "echo \"Error: claude native binary not installed.\" >&2\nexit 1\n";
        CHECK(!IsValidWindowsPe(reinterpret_cast<const unsigned char*>(stub.data()), stub.size()));
        CHECK(!IsValidWindowsPe(nullptr, 0));
        CHECK(StubHint(reinterpret_cast<const unsigned char*>(stub.data()), stub.size()) ==
              "Error: claude native binary not installed.");

        const std::string npmCmd =
            "@ECHO off\r\n"
            "SET dp0=%~dp0\r\n"
            "\"%dp0%\\node_modules\\@anthropic-ai\\claude-code\\bin\\claude.exe\" %*\r\n";
        const auto exes = ExtractCmdTargetExes(npmCmd, "C:\\Users\\me\\AppData\\Roaming\\npm");
        CHECK(exes.size() == 1 &&
              exes[0] == "C:\\Users\\me\\AppData\\Roaming\\npm\\node_modules\\@anthropic-ai\\claude-code\\bin\\claude.exe");
        // Wrapper invoking node.exe on a .js script should not flag node.exe as an agent binary stub.
        const std::string nodeCmd = "\"%dp0%\\node.exe\" \"%dp0%\\node_modules\\pkg\\cli.js\" %*\r\n";
        CHECK(ExtractCmdTargetExes(nodeCmd, "C:\\Users\\me\\AppData\\Roaming\\npm").empty());
    }
    TestAgentStubsEdges();
    TestLocalModelNames();
    TestCustomAgents();
    TestAgentFiles();
}

static void TestContainers() {
    using namespace tn::containers;
    const std::string ps = "0123abcd\tweb\tnginx:1.27\tUp 3 hours\r\n"
                           "4567ef01\tdb,db-alias\tpostgres:17\tUp 2 minutes (healthy)\n"
                           "89ab\t-evil\talpine\tUp 1 second\n"
                           "cdef\tbad name\talpine\tUp\n"
                           "only\ttwo\n"
                           "\n";
    const auto list = ParsePs(ps);
    CHECK(list.size() == 2);
    CHECK(list.size() == 2 && list[0].name == "web" && list[0].image == "nginx:1.27" && list[0].status == "Up 3 hours");
    CHECK(list.size() == 2 && list[1].name == "db" && list[1].id == "4567ef01");
    CHECK(ParsePs("").empty());
    for (const char* ok : {"web", "my_app.1-blue", "0abc"}) CHECK(IsContainerName(ok));
    for (const char* bad : {"", "-x", ".x", "a b", "a;b", "a\"b", "a&b"}) CHECK(!IsContainerName(bad));
    CHECK(list.size() == 2 && list[0].running() && list[1].running());  // the older four columns: taken as running
    CHECK(std::string(PsFormat()) == "{{.ID}}\t{{.Names}}\t{{.Image}}\t{{.Status}}\t{{.State}}");
    CHECK(ShellCommandLine("C:\\Docker\\docker.exe", "web") ==
          "\"C:\\Docker\\docker.exe\" exec -it web sh -c \"if command -v bash >/dev/null 2>&1; then exec bash; else exec sh; fi\"");
    // ps -a with the state: running and stopped ones.
    const auto all = ParsePs("aa\tweb\tnginx\tUp 3 hours\trunning\n"
                             "bb\tcache\tredis\tExited (0) 2 days ago\texited\n"
                             "cc\tfresh\talpine\tCreated\tcreated\n"
                             "dd\tflaky\talpine\tRestarting (1) 5 seconds ago\tRestarting\n");
    CHECK(all.size() == 4 && all[0].running() && !all[1].running() && all[1].status == "Exited (0) 2 days ago" &&
          !all[2].running() && all[3].running() && all[3].state == "restarting");
    CHECK(ContainerCommandLine("C:\\D\\docker.exe", true, "cache") == "\"C:\\D\\docker.exe\" start cache");
    CHECK(ContainerCommandLine("C:\\D\\docker.exe", false, "web") == "\"C:\\D\\docker.exe\" stop web");
    CHECK(ContainerCommandLine("C:\\D\\docker.exe", false, "-x").empty() &&
          ContainerCommandLine("C:\\D\\docker.exe", true, "a;b").empty());
    CHECK(EngineCommandLine("docker", "C:\\D\\docker.exe", true) == "\"C:\\D\\docker.exe\" desktop start --timeout 180");
    CHECK(EngineCommandLine("docker", "C:\\D\\docker.exe", false) == "\"C:\\D\\docker.exe\" desktop stop --timeout 180");
    CHECK(EngineCommandLine("podman", "C:\\P\\podman.exe", true) == "\"C:\\P\\podman.exe\" machine start");
    CHECK(EngineCommandLine("podman", "C:\\P\\podman.exe", false) == "\"C:\\P\\podman.exe\" machine stop");
    CHECK(EngineCommandLine("other", "x", true).empty());

    // Why starting or stopping an engine failed: its last line, as Podman's remote client and Docker's CLI write them.
    CHECK(EngineFailure("Error: podman-machine-default: VM does not exist\n", 125) ==
          "podman-machine-default: VM does not exist (code 125)");
    CHECK(EngineFailure("Starting machine \"podman-machine-default\"\r\nError: unable to start: wsl not found\r\n\r\n", 125) ==
          "unable to start: wsl not found (code 125)");
    // Docker 29: the daemon's error, not the summary after it, with the endpoint's id taken out so the reason fits.
    const std::string id = "abdefc462cea5cdfe7719d66b32356be485b6d58ad5120febed77b95e9c8d37f";
    CHECK(EngineFailure("Error response from daemon: failed to set up container networking: driver failed programming "
                        "external connectivity on endpoint web (" + id + "): Bind for 127.0.0.1:2397 failed: port is "
                        "already allocated\nfailed to start containers: web\n", 1) ==
          "failed to set up container networking: driver failed programming external connectivity on endpoint web: "
          "Bind for 127.0.0.1:2397 failed: port is already allocated (code 1)");
    CHECK(EngineFailure("Error response from daemon: No such image: " + id + "\n", 1) ==
          "No such image: abdefc462cea (code 1)");
    CHECK(EngineFailure("Error response from daemon: \nlast words\n", 1) == "last words (code 1)");
    CHECK(EngineFailure(std::string(70, 'a') + "\n", 1) == std::string(70, 'a') + " (code 1)");  // not an id: 70 digits
    CHECK(EngineFailure("", 1) == "it ended with code 1");
    CHECK(EngineFailure("\r\n \n\t\n", 3) == "it ended with code 3");
    CHECK(EngineFailure("Error: ", 125) == "it ended with code 125");
    CHECK(EngineFailure("Error:   spaced", 125) == "spaced (code 125)");
    CHECK(EngineFailure("Error: \x1b[31mfailed\x1b[0m to stop", 4294967295UL) == "failed to stop (code 4294967295)");
    CHECK(EngineFailure("a\x1b", 2) == "a (code 2)");             // ESC at the very end
    CHECK(EngineFailure("a\x1b[", 2) == "a (code 2)");            // a sequence cut off
    CHECK(EngineFailure("a\x1b]0;title\x07" "b", 2) == "a0;titleb (code 2)");  // OSC: ESC and ] dropped, BEL dropped
    CHECK(EngineFailure(std::string("bad\0byte", 8), 1) == "badbyte (code 1)");
    CHECK(EngineFailure("no newline at the end", 9) == "no newline at the end (code 9)");
    const std::string longLine(500, 'x');
    CHECK(EngineFailure(longLine, 1) == std::string(197, 'x') + "... (code 1)");
    // Cut where a UTF-8 character would be split: before it.
    const std::string accents = std::string(196, 'a') + "\xC3\xA9" + std::string(100, 'b');
    CHECK(EngineFailure(accents, 1) == std::string(196, 'a') + "... (code 1)");
    // A huge output, all junk: no crash, and short.
    std::string junk;
    for (int i = 0; i < 100000; ++i) junk += static_cast<char>(i * 37);
    CHECK(EngineFailure(junk, 1).size() <= 200 + std::string(" (code 1)").size());
}

static void TestVaultParsing() {
    using namespace tn::vault;
    // As `op item list --categories Login --format json` prints them.
    const auto op = ParseOnePasswordList(R"([
        {"id": "abc123", "title": "Router", "vault": {"id": "v1", "name": "Work"}, "category": "LOGIN",
         "additional_information": "admin"},
        {"id": "", "title": "No id"},
        {"id": "def456", "title": "Mail", "category": "LOGIN"}])");
    CHECK(op.size() == 2 && op[0] == (Entry{"1password", "abc123", "Router (Work)", "admin"}));
    CHECK(op.size() == 2 && op[1].title == "Mail" && op[1].user.empty());
    CHECK(ParseOnePasswordList("not json").empty() && ParseOnePasswordList("{}").empty());
    // As `bw list items` prints them: logins only, and nothing of the password kept.
    const auto bw = ParseBitwardenList(R"([
        {"id": "1", "type": 1, "name": "Switch", "login": {"username": "ops", "password": "hunter2"}},
        {"id": "2", "type": 2, "name": "A note", "notes": "x"},
        {"id": "3", "type": 1, "name": "No login"}])");
    CHECK(bw.size() == 1 && bw[0] == (Entry{"bitwarden", "1", "Switch", "ops"}));
    CHECK(BitwardenStatus(R"({"serverUrl": null, "status": "locked"})") == "locked" && BitwardenStatus("x").empty());
    // As `keepassxc-cli export -f csv` prints them: the root group's name dropped, the recycle bin left out, quoted
    // fields with commas, doubled quotes and line breaks.
    const auto kp = ParseKeePassCsv(
        "\"Group\",\"Title\",\"Username\",\"Password\",\"URL\",\"Notes\"\r\n"
        "\"Passwords\",\"Router\",\"admin\",\"pw1\",\"\",\"\"\r\n"
        "\"Passwords/Work, old\",\"Mail \"\"main\"\"\",\"me@x\",\"pw2\",\"\",\"line one\r\nline two\"\r\n"
        "\"Passwords/Recycle Bin\",\"Gone\",\"x\",\"pw3\",\"\",\"\"\r\n"
        "\"Passwords\",\"\",\"untitled\",\"pw4\",\"\",\"\"\r\n",
        "C:\\db.kdbx");
    CHECK(kp.size() == 2 && kp[0] == (Entry{"keepass", "Router", "Router", "admin", "C:\\db.kdbx"}));
    CHECK(kp.size() == 2 && kp[1].id == "Work, old/Mail \"main\"" && kp[1].user == "me@x");
    CHECK(ParseKeePassCsv("", "x").empty() && ParseKeePassCsv("a,b\r\n1,2\r\n", "x").empty());
    // keepassxc-cli's command line: a key file, a YubiKey's slot (only as -y takes one), and no password.
    for (const char* ok : {"1", "2", "2:12345678"}) CHECK(IsYubiKeySlot(ok));
    for (const char* bad : {"", "0", "3", "2:", "2:12a", "12", "2 --help", "2:123456789012345"}) CHECK(!IsYubiKeySlot(bad));
    CHECK(KeePassArguments("export -f csv", "C:\\db.kdbx", {}) == "export -f csv -q C:\\db.kdbx");
    CHECK(KeePassArguments("export -f csv", "C:\\My Files\\db.kdbx", {"C:\\k.key", "2:1234", true}) ==
          "export -f csv -q -k C:\\k.key -y 2:1234 --no-password \"C:\\My Files\\db.kdbx\"");
    CHECK(KeePassArguments("show", "db.kdbx", {"", "2 -k evil", false}) == "show -q db.kdbx");
    // As `dcli password --output json` prints them.
    const auto dl = ParseDashlaneList(R"([
        {"id": "{AB-1}", "title": "Shop", "login": "buyer", "password": "x"},
        {"id": "{AB-2}", "title": "", "url": "https://example.com", "email": "me@example.com"},
        {"title": "No id"}])");
    CHECK(dl.size() == 2 && dl[0] == (Entry{"dashlane", "{AB-1}", "Shop", "buyer"}));
    CHECK(dl.size() == 2 && dl[1].title == "https://example.com" && dl[1].user == "me@example.com");
    // As `keeper list -l --format json` and `keeper get --format json -- <uid>` print them.
    CHECK(IsKeeperUid("AbCd_1234-xyz") && IsKeeperUid("-leadingDashOk") &&
          !IsKeeperUid("") && !IsKeeperUid("bad uid") && !IsKeeperUid("uid;whoami"));
    CHECK(KeeperArguments("list -l --format json") == "list -l --format json");
    CHECK(KeeperArguments("list -l --format json", "C:\\My Keeper\\config.json") ==
          "--config \"C:\\My Keeper\\config.json\" list -l --format json");
    const auto kc = ParseKeeperList(R"([
        {"record_uid": "UID_Login1", "type": "login", "title": "Prod Bastion", "description": "ops@corp"},
        {"uid": "UID_Server2", "type": "serverCredentials", "title": "DB Host", "login": "dbadmin"},
        {"record_uid": "UID_Card3", "type": "paymentCard", "title": "Corp Card", "description": "4111"},
        {"record_uid": "bad uid!", "type": "login", "title": "Unsafe"},
        {"record_uid": "UID_V2", "title": "Legacy Box", "login": "root"}])");
    CHECK(kc.size() == 3 && kc[0] == (Entry{"keeper", "UID_Login1", "Prod Bastion", "ops@corp"}));
    CHECK(kc.size() == 3 && kc[1] == (Entry{"keeper", "UID_Server2", "DB Host", "dbadmin"}));
    CHECK(kc.size() == 3 && kc[2] == (Entry{"keeper", "UID_V2", "Legacy Box", "root"}));
    CHECK(ParseKeeperList("not json").empty());
    std::string kpw;
    CHECK(ParseKeeperPassword(R"({"password": "v2-secret!"})", kpw) && kpw == "v2-secret!");
    CHECK(ParseKeeperPassword(R"({"fields": [{"type": "login", "value": ["ops"]}, {"type": "password", "value": ["v3-secret#9"]}]})", kpw) &&
          kpw == "v3-secret#9");
    CHECK(ParseKeeperPassword(R"({"fields": [], "custom": [{"type": "secret", "value": "custom-pw"}]})", kpw) &&
          kpw == "custom-pw");
    CHECK(!ParseKeeperPassword(R"({"fields": [{"type": "login", "value": ["ops"]}]})", kpw) && kpw.empty());
    CHECK(!ParseKeeperPassword("invalid", kpw) && kpw.empty());
    // Entries as a host's saved password names them, and back; each is a reference Termi-nous accepts.
    {
        const Entry entries[] = {{"1password", "abc123", "GitHub", "me"},
                                 {"bitwarden", "3f2a-11", "Router", "admin"},
                                 {"dashlane", "{D-1}", "NAS", ""},
                                 {"keeper", "UID_Login1", "Prod Bastion", ""},
                                 {"keepass", "Servers/Router", "Servers/Router", "root", R"(C:\db\work.kdbx)"}};
        const char* refs[] = {"op:abc123", "bw:3f2a-11", "dashlane:{D-1}", "keeper:UID_Login1",
                              R"(keepass:C:\db\work.kdbx|Servers/Router)"};
        for (size_t i = 0; i < 5; ++i) {
            CHECK(SecretRef(entries[i]) == refs[i]);
            Entry back;
            CHECK(EntryFromRef(refs[i], back) && back.source == entries[i].source && back.id == entries[i].id &&
                  back.where == entries[i].where);
            CredentialRef parsed;
            CHECK(ParseCredentialRef(refs[i], parsed) && parsed.kind == CredentialRef::Manager);
        }
        CHECK(SecretRef(Entry{"credman", "MyServer", "MyServer", ""}).empty());
        Entry none;
        for (const char* bad : {"vault:x", "cred:x", "bw:", "bw:--session=x", "op:-x", "keeper:bad uid!", "keepass:db.kdbx",
                                "keepass:db.kdbx|-x"})
            CHECK(!EntryFromRef(bad, none));
    }
    // Arguments as Windows programs read them back.
    CHECK(QuoteArgument("Router") == "Router" && QuoteArgument("") == "\"\"");
    CHECK(QuoteArgument("Work/Mail \"main\"") == "\"Work/Mail \\\"main\\\"\"");
    CHECK(QuoteArgument("C:\\My Files\\") == "\"C:\\My Files\\\\\"" && QuoteArgument("C:\\x") == "C:\\x");
    // Finding entries: each word, in the name or user name, whatever the case.
    std::vector<Entry> all = op;
    all.insert(all.end(), bw.begin(), bw.end());
    CHECK(FilterEntries(all, "").size() == 3);
    CHECK(FilterEntries(all, "ROUTER").size() == 1 && FilterEntries(all, "work admin").size() == 1);
    CHECK(FilterEntries(all, "ops").size() == 1 && FilterEntries(all, "router ops").empty());
    std::string s = "secret\r\n";
    TrimLineEnd(s);
    CHECK(s == "secret");
    Wipe(s);
    CHECK(s.empty());
}

static void TestFtpParsing() {
    using namespace tn::ftp;
    // Replies: one line, and several (the last with the same code and a space); lines that aren't replies ignored.
    ReplyReader reader;
    Reply r;
    CHECK(reader.Feed("230 Logged in.", r) && r.code == 230 && r.text == "Logged in." && r.positive());
    CHECK(!reader.Feed("211-Features:", r) && !reader.Feed(" MLST type*;size*;modify*;", r) && !reader.Feed(" UTF8", r));
    CHECK(!reader.Feed("211-not the end", r) && !reader.Feed("200 not the end either", r));
    CHECK(reader.Feed("211 End", r) && r.code == 211 && r.text.find(" UTF8") != std::string::npos);
    const auto features = ParseFeatures(r.text);
    CHECK(std::find(features.begin(), features.end(), "MLST") != features.end() &&
          std::find(features.begin(), features.end(), "UTF8") != features.end());
    CHECK(!reader.Feed("hello", r) && reader.Feed("530 Not logged in", r) && r.code == 530 && !r.positive());

    // Passive mode addresses.
    std::string host;
    int port = 0;
    CHECK(ParsePasv("Entering Passive Mode (192,168,1,2,195,80).", host, port) && host == "192.168.1.2" && port == 50000);
    CHECK(ParsePasv("Entering Passive Mode 10,0,0,1,4,1", host, port) && host == "10.0.0.1" && port == 1025);
    CHECK(!ParsePasv("Entering Passive Mode (1,2,3,4,5)", host, port) && !ParsePasv("(1,2,3,256,1,1)", host, port));
    CHECK(ParseEpsv("Entering Extended Passive Mode (|||50001|)", port) && port == 50001);
    CHECK(!ParseEpsv("Entering Extended Passive Mode (|||x|)", port) && !ParseEpsv("(|1|2|3|)", port));
    CHECK(ParsePwd("\"/home/me\" is the current directory") == "/home/me");
    CHECK(ParsePwd("\"/say \"\"hi\"\"\" is current") == "/say \"hi\"" && ParsePwd("no quotes").empty());

    // MLSD: folders first, then by name; the folder itself and its parent left out; times in UTC.
    const auto mlsd = ParseListing(
        "type=cdir;modify=20240101000000; .\r\n"
        "type=pdir;modify=20240101000000; ..\r\n"
        "type=file;size=12;modify=20240102030405.123; notes.txt\r\n"
        "type=dir;modify=20240102030405; Docs\r\n"
        "Type=OS.unix=slink:/etc;modify=20240102030405; etc link\r\n",
        true, 0);
    CHECK(mlsd.size() == 3 && mlsd[0].name == "Docs" && mlsd[0].folder && !mlsd[0].hasSize);
    CHECK(mlsd.size() == 3 && mlsd[1].name == "etc link" && mlsd[1].link && !mlsd[1].folder);
    CHECK(mlsd.size() == 3 && mlsd[2].name == "notes.txt" && mlsd[2].hasSize && mlsd[2].size == 12 &&
          mlsd[2].modified == 1704164645 && mlsd[2].modifiedUtc);
    CHECK(ParseMlsdTime("2024010203040") == -1 && ParseMlsdTime("20241302030405") == -1);

    // A name with a slash would lead out of the folder.
    CHECK(ParseListing("type=file;size=1; ../../x\r\ntype=dir; a/b\r\ntype=file;size=1; ok\r\n", true, 0).size() == 1);

    // LIST, as Unix servers print it (with and without a group, a year or a time) and as IIS does.
    const int64_t now = 1704164645 + 30 * 86400;  // early February 2024
    Entry e;
    CHECK(ParseListLine("drwxr-xr-x    2 me       staff        4096 Jan  2 03:04 My Docs", now, e) && e.folder &&
          e.name == "My Docs" && e.modified == 1704164640 && !e.modifiedUtc);
    CHECK(ParseListLine("-rw-r--r--    1 me    1234 Mar 15  2021 old file.txt", now, e) && !e.folder && e.hasSize &&
          e.size == 1234 && e.name == "old file.txt");
    CHECK(ParseListLine("-rw-r--r--    1 me me 5 Dec 30 23:00 late.txt", now, e) && e.modified == 1703977200);  // 2023
    CHECK(ParseListLine("lrwxrwxrwx 1 root root 7 Jan  2 03:04 bin -> usr/bin", now, e) && e.link && e.name == "bin");
    CHECK(ParseListLine("01-02-24  03:04PM       <DIR>          Web Site", now, e) && e.folder && e.name == "Web Site" &&
          e.modified == 1704164645 - 5 + 12 * 3600);
    CHECK(ParseListLine("01-02-24  12:04AM                 2048 a.bin", now, e) && e.size == 2048 && e.name == "a.bin");
    CHECK(!ParseListLine("total 12", now, e) && !ParseListLine("drwxr-xr-x 2 me me 4096 Jan  2 03:04 .", now, e));

    // Names that can be sent, paths, and sites as saved.
    CHECK(SafeArgument("a b.txt") && !SafeArgument("a\r\nDELE b") && !SafeArgument(""));
    CHECK(Join("/", "pub") == "/pub" && Join("/pub", "a") == "/pub/a" && Parent("/pub/a") == "/pub" &&
          Parent("/pub") == "/" && Parent("/pub/") == "/");
    Site site;
    site.name = "Files";
    site.host = "ftp.example.com";
    site.user = "me";
    site.certificate = "AB:CD";
    Site back;
    CHECK(SiteFromJson(SiteToJson(site), back) && back == site && !SiteToJson(site).has("port"));
    site.security = Security::kImplicitTls;
    site.port = 990;
    CHECK(SiteFromJson(SiteToJson(site), back) && back == site && !SiteToJson(site).has("port"));
    Json j;
    CHECK(Json::Parse(R"({"host": "h", "security": "bogus"})", j) && SiteFromJson(j, back) &&
          back.security == Security::kExplicitTls && back.port == 21 && back.name == "h");
    CHECK(Json::Parse(R"([{"host": "bad host"}, {"host": "h", "user": "a\nb"}, {"host": "ok", "port": 70000}, {"host": "fine"}])", j) &&
          SitesFromJson(j).size() == 1);
    // A saved password named: kept; one that can't name an entry is dropped rather than the site.
    site.passwordFrom = "vault:ftp-files";
    CHECK(SiteFromJson(SiteToJson(site), back) && back == site && SiteToJson(site)["passwordFrom"].asString() == "vault:ftp-files");
    CHECK(Json::Parse(R"({"host": "h", "passwordFrom": "nonsense"})", j) && SiteFromJson(j, back) && back.passwordFrom.empty());
    const unsigned char bytes[] = {0xab, 0x01};
    CHECK(FormatFingerprint(bytes, 2) == "AB:01");
}

// What AI agents and other modern terminal programs rely on.
static void TestAgentTerminalFeatures() {
    {
        // Repeats and tabs asked for in huge numbers: a screenful, and the last column.
        Terminal t(10, 3, 1000);
        t.Feed("x\x1b[4b");
        CHECK(t.cursorX() == 5 && t.LineText(t.firstLine()) == U"xxxxx");
        t.Feed("\x1b[999999b");
        CHECK(t.endLine() - t.firstLine() <= 4);
        t.Feed("\r\x1b[999999I");
        CHECK(t.cursorX() == 9);
    }
    Terminal t(40, 5);
    std::string replies;
    t.onResponse = [&](const std::string& r) { replies += r; };
    std::vector<std::pair<std::string, std::string>> notes;
    t.onNotify = [&](const std::string& title, const std::string& body) { notes.push_back({title, body}); };

    // Modes, and asking about them (DECRQM).
    t.Feed("\x1b[?2026$p\x1b[?1004$p\x1b[?9999$p");
    CHECK(replies == "\x1b[?2026;2$y\x1b[?1004;2$y\x1b[?9999;0$y");
    replies.clear();
    t.Feed("\x1b[?2026h\x1b[?1004h\x1b[?2004h\x1b[?2026$p\x1b[4$p");
    CHECK(t.synchronizedOutput() && t.focusReporting() && t.bracketedPaste());
    CHECK(replies == "\x1b[?2026;1$y\x1b[4;2$y");
    t.Feed("\x1b[?2026l\x1b[?1004l");
    CHECK(!t.synchronizedOutput() && !t.focusReporting());

    // The Kitty keyboard protocol's flags: pushed, set, asked about and popped, apart for each screen.
    replies.clear();
    t.Feed("\x1b[?u");
    CHECK(replies == "\x1b[?0u" && t.keyboardFlags() == 0);
    t.Feed("\x1b[>1u");
    CHECK(t.keyboardFlags() == 1);
    t.Feed("\x1b[>3u\x1b[=4;2u");
    CHECK(t.keyboardFlags() == 7);
    t.Feed("\x1b[=2;3u");
    CHECK(t.keyboardFlags() == 5);
    t.Feed("\x1b[?1049h");
    CHECK(t.keyboardFlags() == 0);  // the other screen has a stack of its own
    t.Feed("\x1b[>8u\x1b[?1049l");
    CHECK(t.keyboardFlags() == 5);
    t.Feed("\x1b[<u");
    CHECK(t.keyboardFlags() == 1);
    t.Feed("\x1b[<5u");
    CHECK(t.keyboardFlags() == 0);

    // OSC 8 hyperlinks on the cells printed while one is open; the same address keeps its id.
    t.Feed("\x1b[2J\x1b[H\x1b]8;;https://example.com/a\x1b\\ab\x1b]8;;\x1b\\c\x1b]8;id=x;https://example.com/a\x07" "d");
    const Line& line = t.GetLine(t.screenTop());
    CHECK(line.cells[0].link != 0 && line.cells[1].link == line.cells[0].link && line.cells[2].link == 0);
    CHECK(line.cells[3].link == line.cells[0].link && t.LinkTarget(line.cells[0].link) == "https://example.com/a");
    CHECK(t.LinkTarget(0).empty() && t.LinkTarget(60001).empty());

    // Notifications: OSC 9 with a message and OSC 777 notify; OSC 9's numbered commands are something else.
    t.Feed("\x1b]9;Claude is waiting for approval\x07");
    t.Feed("\x1b]777;notify;Codex;Task done\x1b\\");
    t.Feed("\x1b]9;9;C:\\work\x07\x1b]9;4;1;42\x07");
    CHECK(notes.size() == 2);
    CHECK(notes.size() == 2 && notes[0].first.empty() && notes[0].second == "Claude is waiting for approval");
    CHECK(notes.size() == 2 && notes[1].first == "Codex" && notes[1].second == "Task done");
    CHECK(t.workingDirectory() == "C:\\work" && t.progressState() == 1 && t.progressValue() == 42);
    t.Feed("\x1b]9;4;0;0\x07");
    CHECK(t.progressState() == 0);
    t.Feed("\x1b]9;4;2;150\x07");
    CHECK(t.progressState() == 2 && t.progressValue() == 100);  // kept in range
    CHECK(ProgressRank(2) > ProgressRank(4) && ProgressRank(4) > ProgressRank(1) && ProgressRank(1) > ProgressRank(3) &&
          ProgressRank(3) > ProgressRank(0));
}

// Inline images: iTerm2's OSC 1337 File= and Sixel.
static void TestInlineImages() {
    const std::string png1x1 = "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==";
    std::string file;
    CHECK(Base64Decode(png1x1, file) && file.size() == 70);
    int w = 0, h = 0;
    CHECK(ImageFileSize(file, w, h) && w == 1 && h == 1);
    CHECK(ImageFileSize(std::string("GIF89a\x20\x00\x10\x00", 10), w, h) && w == 32 && h == 16);
    CHECK(!ImageFileSize("not an image", w, h) && !Base64Decode("ab$c", file));
    // A big PNG header: 300 x 120.
    std::string bigPng = std::string("\x89PNG\r\n\x1a\n", 8) + std::string("\0\0\0\x0dIHDR", 8) +
                         std::string("\0\0\x01\x2c\0\0\0\x78", 8);
    CHECK(ImageFileSize(bigPng, w, h) && w == 300 && h == 120);

    ITermFile f;
    CHECK(ParseITermFile("1337;File=name=eC5wbmc=;width=10;inline=1:" + png1x1, f));
    CHECK(f.args["inline"] == "1" && f.args["width"] == "10" && f.data.size() == 70);
    CHECK(!ParseITermFile("1337;SetMark", f));

    // Sizes: as the image is, in cells, in pixels, as a share, and never wider than the terminal.
    float dw = 0, dh = 0;
    FitImage(300, 120, "auto", "auto", true, 80, 24, 8.0f, 16.0f, dw, dh);
    CHECK(dw == 300.0f && dh == 120.0f);
    FitImage(300, 120, "10", "auto", true, 80, 24, 8.0f, 16.0f, dw, dh);
    CHECK(dw == 80.0f && dh == 32.0f);
    FitImage(300, 120, "auto", "60px", true, 80, 24, 8.0f, 16.0f, dw, dh);
    CHECK(dw == 150.0f && dh == 60.0f);
    FitImage(300, 120, "50%", "auto", true, 80, 24, 8.0f, 16.0f, dw, dh);
    CHECK(dw == 320.0f && dh == 128.0f);
    FitImage(1, 1, "1", "200000000", false, 80, 24, 8.0f, 16.0f, dw, dh);  // a program can ask for anything
    CHECK(dh == 500 * 16.0f && dw >= 1.0f);
    FitImage(1, 1, "1e300", "1e300", false, 80, 24, 8.0f, 16.0f, dw, dh);
    CHECK(dw >= 1.0f && dw <= 640.0f && dh >= 1.0f && dh <= 500 * 16.0f);
    FitImage(3000, 1200, "auto", "auto", true, 80, 24, 8.0f, 16.0f, dw, dh);
    CHECK(dw == 640.0f && dh == 256.0f);

    // Sixel: colour 1 defined as red, then a band of two full columns, repeated, and another band.
    std::vector<uint32_t> px;
    CHECK(DecodeSixel("#1;2;100;0;0#1~~-!3~", true, 0, px, w, h));
    CHECK(w == 3 && h == 12 && px.size() == 36);
    CHECK(px.size() == 36 && px[0] == 0xFFFF0000u && px[1] == 0xFFFF0000u && px[2] == 0u);  // the third is clear
    CHECK(px.size() == 36 && px[6 * 3 + 2] == 0xFFFF0000u);
    CHECK(DecodeSixel("\"1;1;4;6#2@", false, 0x102030, px, w, h) && w == 4 && h == 6);  // declared size, background
    CHECK(px.size() == 24 && px[0] == 0xFFCC2121u && px[1] == 0xFF102030u);  // the VT340's colour 2, and background
    CHECK(!DecodeSixel("", false, 0, px, w, h));

    // In the terminal: placed at the cursor, which goes to the line under it.
    Terminal t(20, 10);
    t.SetCellSize(8.0f, 16.0f);
    t.Feed("ab\x1b]1337;File=inline=1;width=3;height=2:" + png1x1 + "\x07");
    CHECK(t.images().size() == 1);
    CHECK(t.images().size() == 1 && t.images()[0].col == 2 && t.images()[0].cols == 3 && t.images()[0].rows == 2 &&
          t.images()[0].line == t.screenTop());
    CHECK(t.cursorY() == 2 && t.cursorX() == 0);
    // Not inline: a download, not shown.
    t.Feed("\x1b]1337;File=inline=0:" + png1x1 + "\x07");
    CHECK(t.images().size() == 1);
    // Sixel, through DCS.
    t.Feed("\x1bPq#1;2;0;0;100#1~~~~~~~~-~~~~~~~~\x1b\\");
    CHECK(t.images().size() == 2 && t.images()[1].image->pixelWidth == 8 && t.images()[1].image->pixelHeight == 12);
    CHECK(t.images().size() == 2 && t.images()[1].cols == 1 && t.images()[1].rows == 1);
    // Text printed over one removes it; clearing the screen removes the rest.
    t.Feed("\x1b[1;4HX");
    CHECK(t.images().size() == 1);
    t.Feed("\x1b[2J");
    CHECK(t.images().empty());
}

// The Kitty graphics protocol, through APC.
static void TestKittyGraphics() {
    const std::string png1x1 = "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==";
    Terminal t(20, 10);
    t.SetCellSize(8.0f, 16.0f);
    std::string replies;
    t.onResponse = [&](const std::string& r) { replies += r; };
    // The query programs send to see whether it's supported: answered, nothing shown.
    t.Feed("\x1b_Gi=31,s=1,v=1,a=q,t=d,f=24;AAAA\x1b\\");
    CHECK(replies == "\x1b_Gi=31;OK\x1b\\" && t.images().empty());
    // A PNG sent and shown, in 3 x 2 cells.
    replies.clear();
    t.Feed("ab\x1b_Ga=T,f=100,i=1,c=3,r=2;" + png1x1 + "\x1b\\");
    CHECK(t.images().size() == 1 && replies == "\x1b_Gi=1;OK\x1b\\");
    CHECK(t.images().size() == 1 && t.images()[0].col == 2 && t.images()[0].cols == 3 && t.images()[0].rows == 2);
    CHECK(t.cursorY() == 2);
    // Raw RGB, two pixels, in two pieces, quietly; C=1 leaves the cursor where it was.
    replies.clear();
    t.Feed("\x1b[5;1H\x1b_Ga=T,f=24,s=2,v=1,i=2,q=1,C=1,m=1;/wAA\x1b\\");
    CHECK(t.images().size() == 1);
    t.Feed("\x1b_Gm=0;AP8A\x1b\\");
    CHECK(t.images().size() == 2 && replies.empty() && t.cursorY() == 4 && t.cursorX() == 0);
    CHECK(t.images().size() == 2 && t.images()[1].image->pixelWidth == 2 && t.images()[1].image->pixels.size() == 2 &&
          t.images()[1].image->pixels[0] == 0xFFFF0000u && t.images()[1].image->pixels[1] == 0xFF00FF00u);
    // Shown again by id; an unknown id and compression are refused.
    t.Feed("\x1b[8;1H\x1b_Ga=p,i=1\x1b\\");
    CHECK(t.images().size() == 3);
    replies.clear();
    t.Feed("\x1b_Ga=p,i=9\x1b\\\x1b_Ga=T,f=100,o=z,i=5;" + png1x1 + "\x1b\\\x1b_Ga=T,t=f,i=6;L2V0Yy9wYXNzd2Q=\x1b\\");
    CHECK(replies.find("i=9;ENOENT") != std::string::npos && replies.find("i=5;ENOTSUPPORTED") != std::string::npos &&
          replies.find("i=6;ENOTSUPPORTED") != std::string::npos && t.images().size() == 3);
    // Deleted by id (both placements of image 1), then all.
    t.Feed("\x1b_Ga=d,d=i,i=1\x1b\\");
    CHECK(t.images().size() == 1 && t.images()[0].image->kittyId == 2);
    t.Feed("\x1b_Ga=d\x1b\\");
    CHECK(t.images().empty());
    // 256 are kept: past that the oldest goes, whatever its id, and one sent again counts as new.
    t.Feed("\x1b_Ga=d,d=A\x1b\\");
    auto send = [&](int id) { t.Feed("\x1b_Ga=t,f=24,s=1,v=1,i=" + std::to_string(id) + ";AAAA\x1b\\"); };
    for (int id = 1000; id < 1256; ++id) send(id);
    send(1000);
    send(1);
    replies.clear();
    t.Feed("\x1b_Ga=p,i=1\x1b\\\x1b_Ga=p,i=1000\x1b\\\x1b_Ga=p,i=1001\x1b\\\x1b_Ga=p,i=1002\x1b\\");
    CHECK(replies.find("i=1;OK") != std::string::npos && replies.find("i=1000;OK") != std::string::npos &&
          replies.find("i=1001;ENOENT") != std::string::npos && replies.find("i=1002;OK") != std::string::npos);
    t.Feed("\x1b_Ga=d\x1b\\\x1b[H");
    // Other APC strings are ignored and don't print.
    t.Feed("\x1b_Xhello\x1b\\");
    CHECK(t.images().empty() && t.cursorX() == 0);
}

// The output inspector's readers: JSON, YAML, delimited and column tables, and picking which a text is.
// The inspector's text view: Markdown with GitHub's extensions (CommonMark itself is checked against its
// specification's examples by markdown_spec), syntax highlighting, and the RTF the rich edit control is given.
// The Python plugin's logic: versions, the Store's alias, WSL's probe, conda's command line, names and order.
static void TestPython() {
    using namespace tn::python;
    CHECK(CompareVersions("3.12.10", "3.12.9") > 0);
    CHECK(CompareVersions("3.9", "3.10") < 0);
    CHECK(CompareVersions("3.12", "3.12.0") < 0);
    CHECK(CompareVersions("3.12.1", "3.12.1") == 0);
    CHECK(CompareVersions("", "2.7") < 0);
    // A program's PE header: 32-bit x86, 64-bit, cut short, and said to be just under 4 GB into the file.
    std::vector<unsigned char> exe(70, 0);
    exe[0] = 'M', exe[1] = 'Z', exe[60] = 64, exe[64] = 'P', exe[65] = 'E', exe[68] = 0x4C, exe[69] = 0x01;
    CHECK(Is32BitExe(exe.data(), exe.size()) && !Is32BitExe(exe.data(), 69) && !Is32BitExe(exe.data(), 10) && !Is32BitExe(nullptr, 0));
    exe[68] = 0x64, exe[69] = 0x86;
    CHECK(!Is32BitExe(exe.data(), exe.size()));
    exe[60] = 0xFA, exe[61] = exe[62] = exe[63] = 0xFF;
    CHECK(!Is32BitExe(exe.data(), exe.size()));
    CHECK(CompareVersions("3.13.0rc1", "3.13.0") == 0);
    CHECK(VersionIn("Python 3.12.3") == "3.12.3");
    CHECK(VersionIn("cpython-3.12.10-windows-x86_64-none") == "3.12.10");
    CHECK(VersionIn("python-3.11.5-h955ad1f_0.json") == "3.11.5");
    CHECK(VersionIn("3.13t") == "3.13");  // a free-threaded build's tag
    CHECK(VersionIn("python312") == "");  // no dot: not a version
    CHECK(VersionIn("x86_64") == "");
    CHECK(VersionIn("3.12.") == "3.12");
    CHECK(StoreFamily("PythonSoftwareFoundation.Python.3.12_3.12.2800.0_x64__qbz5n2kfra8p0") ==
          "PythonSoftwareFoundation.Python.3.12_qbz5n2kfra8p0");
    CHECK(StoreFamily("Python312") == "");
    CHECK(StoreFamily("a_b__c\\d") == "");
    CHECK(IsDistroName("Ubuntu-24.04") && IsDistroName("FedoraLinux-45"));
    CHECK(!IsDistroName("") && !IsDistroName("a b") && !IsDistroName("a;b") && !IsDistroName(std::string(65, 'a')));
    CHECK(IsWslPath("/usr/bin/python3.12") && IsWslPath("/home/me/.pyenv/versions/3.12.10/bin/python3"));
    CHECK(!IsWslPath("python3") && !IsWslPath("/usr/bin/python3; rm -rf /") && !IsWslPath("/a/../b") &&
          !IsWslPath("/usr/bin/py thon") && !IsWslPath("/usr/bin/$(x)") && !IsWslPath("/usr/bin/`x`"));
    // The probe has no single quote, as it goes inside sh -lc '...'.
    CHECK(WslProbeCommand().find('\'') == std::string::npos);
    CHECK(WslProbeCommand().find("tn-python") != std::string::npos);
    const auto probe = ParseWslProbe("Welcome to Ubuntu\r\ntn-python 3.12.3 /usr/bin/python3.12\r\n"
                                     "tn-python 3.10.12 /usr/local/bin/python3.10\n"
                                     "tn-python 3.12.3 /usr/bin/python3.12\n"            // twice: once
                                     "tn-python 3.9.1 /usr/bin/python3; echo x\n"        // unsafe: left out
                                     "tn-python 3.9.1 /usr/bin/python3 extra\n"          // more words: left out
                                     "tn-python nope /usr/bin/python3\n"                 // no version: left out
                                     "tn-python 3.11.4\n");                              // no path: left out
    CHECK(probe.size() == 2);
    CHECK(probe.size() == 2 && probe[0].first == "3.12.3" && probe[0].second == "/usr/bin/python3.12");
    CHECK(probe.size() == 2 && probe[1].first == "3.10.12" && probe[1].second == "/usr/local/bin/python3.10");
    const auto envs = ParseCondaEnvironments("C:\\ProgramData\\miniconda3\r\n\r\n# comment\nC:\\Users\\me\\.conda\\envs\\Whisper\n"
                                             "C:\\ProgramData\\miniconda3\n");
    CHECK(envs.size() == 2 && envs[0] == "C:\\ProgramData\\miniconda3" && envs[1] == "C:\\Users\\me\\.conda\\envs\\Whisper");
    const std::string conda = CondaCommandLine("C:\\e\\W", "W", "C:\\e\\W\\python.exe");
    CHECK(conda.rfind("cmd.exe /d /s /c \"set \"PATH=C:\\e\\W;C:\\e\\W\\Library\\mingw-w64\\bin;", 0) == 0);
    CHECK(conda.find("C:\\e\\W\\Library\\bin;C:\\e\\W\\Scripts;C:\\e\\W\\bin;%PATH%\"") != std::string::npos);
    CHECK(conda.find("set \"CONDA_DEFAULT_ENV=W\"") != std::string::npos);
    const std::string tail = "&& \"C:\\e\\W\\python.exe\"\"";
    CHECK(conda.size() > tail.size() && conda.compare(conda.size() - tail.size(), tail.size(), tail) == 0);
    CHECK(CondaCommandLine("C:\\a&b", "x", "C:\\a&b\\python.exe").empty());  // can't go on cmd.exe's line safely
    CHECK(CondaCommandLine("C:\\100%", "x", "C:\\100%\\python.exe").empty());
    // A conda environment whose folder can't go through cmd.exe starts as a plain Python.
    Install unsafe;
    unsafe.source = Source::Conda;
    unsafe.exe = "C:\\a&b\\python.exe";
    unsafe.envRoot = "C:\\a&b";
    CHECK(CommandLine(unsafe) == "\"C:\\a&b\\python.exe\"");
    Install bad;
    bad.exe = "C:\\x\"y\\python.exe";
    CHECK(CommandLine(bad).empty());

    std::vector<Install> list;
    auto add = [&](Source source, const std::string& version, const std::string& exe, const std::string& detail = {}) {
        Install i;
        i.source = source;
        i.version = version;
        i.exe = exe;
        i.detail = detail;
        if (source == Source::Conda) i.envRoot = exe.substr(0, exe.rfind('\\'));
        list.push_back(i);
    };
    add(Source::Wsl, "3.12.3", "/usr/bin/python3.12", "Ubuntu");
    add(Source::Store, "3.12.10", "C:\\Users\\me\\AppData\\Local\\Microsoft\\WindowsApps\\python3.12.exe");
    add(Source::PythonOrg, "3.9.13", "C:\\Python39\\python.exe");
    add(Source::Conda, "3.11.5", "C:\\Users\\me\\.conda\\envs\\Whisper\\python.exe", "Whisper");
    add(Source::PythonOrg, "3.13.1", "C:\\Python313\\python.exe");
    add(Source::Path, "3.13.1", "C:\\tools\\py\\python.exe");
    add(Source::Wsl, "3.13.0", "/usr/bin/python3.13", "Fedora");
    add(Source::Wsl, "3.10.1", "/usr/bin/python3; x", "Ubuntu");  // unsafe: left out
    add(Source::Path, "", "C:\\odd\\python.exe");
    Finish(list);
    CHECK(list.size() == 8);
    if (list.size() == 8) {
        CHECK(list[0].name == "Python 3.13.1" && list[0].commandLine == "\"C:\\Python313\\python.exe\"");
        CHECK(list[1].name == "Python 3.13.1 (on PATH)");
        CHECK(list[2].name == "Python 3.12.10 (Microsoft Store)");
        CHECK(list[3].name == "Python 3.11.5 (conda: Whisper)" && list[3].commandLine.rfind("cmd.exe /d /s /c ", 0) == 0);
        CHECK(list[4].name == "Python 3.9.13" && list[4].sessionName == "Python 3.9");
        CHECK(list[5].name == "Python (on PATH)" && list[5].sessionName == "Python");
        CHECK(list[6].name == "Python 3.13.0 (WSL: Fedora)" && list[6].commandLine == "wsl.exe -d Fedora --cd ~ -- /usr/bin/python3.13");
        CHECK(list[7].name == "Python 3.12.3 (WSL: Ubuntu)" && list[7].sessionName == "Python 3.12 (Ubuntu)");
        CHECK(list[0].id.rfind("win-", 0) == 0 && list[6].id.rfind("wsl-", 0) == 0 && list[0].id != list[1].id);
        // The id doesn't change with case, and stays the same from one look to the next.
        CHECK(list[0].id == "win-" + Hash("c:\\python313\\python.exe"));
    }
    // Alike names: told apart by folder. 32-bit and free-threaded say so.
    std::vector<Install> twins;
    Install t1;
    t1.source = Source::Path;
    t1.version = "3.12.1";
    t1.exe = "C:\\a\\python.exe";
    Install t2 = t1;
    t2.exe = "C:\\b\\python.exe";
    Install t3 = t1;
    t3.exe = "C:\\c\\python3.12t.exe";
    t3.freeThreaded = true;
    t3.bits32 = true;
    t3.source = Source::PythonOrg;
    twins = {t1, t2, t3};
    Finish(twins);
    CHECK(twins.size() == 3 && twins[0].name == "Python 3.12.1 (free-threaded, 32-bit)");
    CHECK(twins.size() == 3 && twins[1].name == "Python 3.12.1 (on PATH) [C:\\a]" && twins[2].name == "Python 3.12.1 (on PATH) [C:\\b]");
    CHECK(Hash("x") != Hash("y") && Hash("x").size() == 16);
}

static void TestInspectorText() {
    using namespace tn::inspect;
    constexpr size_t npos = std::string::npos;
    // Tables: alignment, a short row filled out, a paragraph line before the header, an escaped pipe in code.
    CHECK(md::ToHtml(md::Parse("| a | b |\n|:--|--:|\n| 1 | 2 |\n| 3 |\n")) ==
          "<table>\n<thead>\n<tr>\n<th align=\"left\">a</th>\n<th align=\"right\">b</th>\n</tr>\n</thead>\n<tbody>\n"
          "<tr>\n<td align=\"left\">1</td>\n<td align=\"right\">2</td>\n</tr>\n<tr>\n<td align=\"left\">3</td>\n"
          "<td align=\"right\"></td>\n</tr>\n</tbody>\n</table>\n");
    {
        const md::Block d = md::Parse("Intro text\n| a | b |\n| - | - |\n| 1 | 2 |\n\nAfter\n");
        CHECK(d.children.size() == 3 && d.children[0].kind == md::Block::Paragraph && d.children[1].kind == md::Block::Table &&
              d.children[1].rows.size() == 2 && d.children[2].kind == md::Block::Paragraph);
        const md::Block e = md::Parse("| x |\n|---|\n| `a\\|b` |\n");
        CHECK(e.children.size() == 1 && e.children[0].rows.size() == 2 && e.children[0].rows[1][0].size() == 1 &&
              e.children[0].rows[1][0][0].kind == md::Inline::Code && e.children[0].rows[1][0][0].text == "a|b");
        // Not a table: the header and delimiter rows differ in cells, or there's no pipe.
        CHECK(md::Parse("| a | b |\n| --- |\n").children[0].kind == md::Block::Paragraph);
        CHECK(md::Parse("a\n---\n").children[0].kind == md::Block::Heading);
    }
    // Task list items.
    {
        const md::Block d = md::Parse("- [x] done\n- [ ] to do\n- [y] not a task\n");
        const auto& items = d.children[0].children;
        CHECK(items.size() == 3 && items[0].task == 1 && items[1].task == 0 && items[2].task == -1);
        CHECK(md::PlainText(items[0].children[0].inlines) == "done" && md::PlainText(items[2].children[0].inlines) == "[y] not a task");
    }
    // Strikethrough, and links found in text (trailing punctuation and an unmatched ")" left out).
    CHECK(md::ToHtml(md::Parse("~~gone~~ ~one~ ~~~three~~~\n")) == "<p><del>gone</del> <del>one</del> ~~~three~~~</p>\n");
    CHECK(md::ToHtml(md::Parse("See www.example.com/a, https://x.org/b?c=1). Mail me@example.com.\n")) ==
          "<p>See <a href=\"http://www.example.com/a\">www.example.com/a</a>, <a href=\"https://x.org/b?c=1\">"
          "https://x.org/b?c=1</a>). Mail <a href=\"mailto:me@example.com\">me@example.com</a>.</p>\n");
    CHECK(md::ToHtml(md::Parse("`www.example.com` [x](http://a.b) http://localhost\n")) ==
          "<p><code>www.example.com</code> <a href=\"http://a.b\">x</a> http://localhost</p>\n");
    md::Options plain;
    plain.gfm = false;
    CHECK(md::ToHtml(md::Parse("~~a~~ www.x.com\n| a |\n|---|\n", plain)) == "<p>~~a~~ www.x.com\n| a |\n|---|</p>\n");
    // Deep nesting and long runs of markers finish, and quickly.
    {
        const auto start = std::chrono::steady_clock::now();
        (void)md::ToHtml(md::Parse(std::string(5000, '>') + " x\n"));
        std::string list;
        for (int k = 0; k < 300; ++k) list += std::string(static_cast<size_t>(k) * 2, ' ') + "- x\n";
        (void)md::ToHtml(md::Parse(list));
        std::string ticks;
        for (int k = 0; k < 4000; ++k) ticks += std::string(static_cast<size_t>(k % 7 + 1), '`') + " a ";
        (void)md::Parse(ticks);
        const std::string stars(20000, '*'), open(20000, '['), close(20000, ']');
        (void)md::Parse(stars + "a" + stars);
        (void)md::Parse(open + "a" + close);
        (void)md::Parse(std::string(20000, '<') + std::string(20000, '&'));
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
#ifdef __SANITIZE_ADDRESS__
        CHECK(ms < 60000);  // about 7 s
#else
        CHECK(ms < 5000);
#endif
    }
    CHECK(md::Language("Python {.x}") == "python" && md::Language("").empty());

    // Highlighting: the token at the first place `what` is found.
    using T = hl::Token;
    auto tokenAt = [](std::string_view code, const char* language, std::string_view what) {
        const size_t at = code.find(what);
        for (const hl::Span& sp : hl::Highlight(code, language))
            if (sp.start <= at && at < sp.start + sp.length) return sp.token;
        return T::Plain;
    };
    const char* json = "{\"name\": \"web\", \"n\": -1.5e3, \"ok\": true}";
    CHECK(tokenAt(json, "json", "\"name\"") == T::Key && tokenAt(json, "json", "\"web\"") == T::String &&
          tokenAt(json, "json", "-1.5e3") == T::Number && tokenAt(json, "json", "true") == T::Literal);
    const char* yaml = "# top\nmodel: openai/x # note\nlist:\n  - name: \"a\"\n    n: 3\nanchor: &base\ntext: |\n  model: not a key\nafter: yes\n";
    CHECK(tokenAt(yaml, "yaml", "# top") == T::Comment && tokenAt(yaml, "yaml", "model") == T::Key &&
          tokenAt(yaml, "yaml", "openai/x") == T::String && tokenAt(yaml, "yaml", "# note") == T::Comment &&
          tokenAt(yaml, "yaml", "name") == T::Key && tokenAt(yaml, "yaml", "\"a\"") == T::String && tokenAt(yaml, "yaml", "3") == T::Number &&
          tokenAt(yaml, "yaml", "&base") == T::Variable && tokenAt(yaml, "yaml", "model: not") == T::String &&
          tokenAt(yaml, "yaml", "after") == T::Key && tokenAt(yaml, "yaml", "yes") == T::Literal);
    const char* cpp = "#include <vector>\n// note\nint main() { return 0x1F + Sum(2.5f); /* c */ }\nconst char* s = \"a\\\"b\";\n";
    CHECK(tokenAt(cpp, "cpp", "#include") == T::Meta && tokenAt(cpp, "cpp", "// note") == T::Comment && tokenAt(cpp, "cpp", "int") == T::Type &&
          tokenAt(cpp, "cpp", "return") == T::Keyword && tokenAt(cpp, "cpp", "0x1F") == T::Number && tokenAt(cpp, "cpp", "Sum") == T::Function &&
          tokenAt(cpp, "cpp", "2.5f") == T::Number && tokenAt(cpp, "cpp", "/* c */") == T::Comment && tokenAt(cpp, "cpp", "\"a") == T::String &&
          tokenAt(cpp, "cpp", "b\"") == T::String);
    const char* ps = "$env:Path -split ';' | Where-Object { $_.Length -gt 1GB } # c\nfunction Get-X { param($Name) }\n";
    CHECK(tokenAt(ps, "powershell", "$env:Path") == T::Variable && tokenAt(ps, "powershell", "-split") == T::Keyword &&
          tokenAt(ps, "powershell", "';'") == T::String && tokenAt(ps, "powershell", "Where-Object") == T::Function &&
          tokenAt(ps, "powershell", "-gt") == T::Keyword && tokenAt(ps, "powershell", "1GB") == T::Number &&
          tokenAt(ps, "powershell", "# c") == T::Comment && tokenAt(ps, "powershell", "function") == T::Keyword &&
          tokenAt(ps, "powershell", "$Name") == T::Variable);
    const char* py = "@dec\ndef f(x):\n    '''doc'''\n    return f\"{x}\" if x else None  # c\n";
    CHECK(tokenAt(py, "py", "@dec") == T::Meta && tokenAt(py, "py", "def") == T::Keyword && tokenAt(py, "py", "'''doc'''") == T::String &&
          tokenAt(py, "py", "f\"") == T::String && tokenAt(py, "py", "None") == T::Literal && tokenAt(py, "py", "# c") == T::Comment);
    const char* sh = "export PATH=\"$HOME/bin\" # c\necho $1 ${X} 'a$b'\n";
    CHECK(tokenAt(sh, "bash", "export") == T::Keyword && tokenAt(sh, "bash", "\"$HOME") == T::String && tokenAt(sh, "bash", "# c") == T::Comment &&
          tokenAt(sh, "bash", "$1") == T::Variable && tokenAt(sh, "bash", "${X}") == T::Variable && tokenAt(sh, "bash", "'a$b'") == T::String);
    CHECK(tokenAt("a#b c", "bash", "#") == T::Plain);  // # inside a word isn't a comment
    const char* diff = "--- a/x\n+++ b/x\n@@ -1 +1 @@\n-old\n+new\n same\n";
    CHECK(tokenAt(diff, "diff", "--- a") == T::Meta && tokenAt(diff, "diff", "@@") == T::Heading && tokenAt(diff, "diff", "-old") == T::Removed &&
          tokenAt(diff, "diff", "+new") == T::Added && tokenAt(diff, "diff", " same") == T::Plain);
    const char* html = "<a href=\"x\">t &amp; <!-- c --></a>";
    CHECK(tokenAt(html, "html", "a ") == T::Tag && tokenAt(html, "html", "href") == T::Attribute && tokenAt(html, "html", "\"x\"") == T::String &&
          tokenAt(html, "html", "&amp;") == T::Literal && tokenAt(html, "html", "<!--") == T::Comment);
    const char* toml = "[server]\nport = 8080 # c\nname = \"web\"\non = true\n";
    CHECK(tokenAt(toml, "toml", "[server]") == T::Heading && tokenAt(toml, "toml", "port") == T::Key && tokenAt(toml, "toml", "8080") == T::Number &&
          tokenAt(toml, "toml", "# c") == T::Comment && tokenAt(toml, "toml", "\"web\"") == T::String && tokenAt(toml, "toml", "true") == T::Literal);
    CHECK(hl::Highlight("anything", "nosuchlanguage").empty() && !hl::Knows("nosuchlanguage") && hl::Knows("YML") && hl::Knows("ps1") &&
          hl::Knows("c#"));

    // RTF: escaping, a document's parts, and braces in the text kept from closing its groups.
    CHECK(rtf::Escape("a\\b{c}\n\t\xC3\xA9\xF0\x9F\x98\x80\x01") == "a\\\\b\\{c\\}\\line \\tab \\u233?\\u-10179?\\u-8704?");
    {
        const rtf::Style style = rtf::ThemeStyle("dark", 0xD6DAE1, 0x8A93A3, 0x11141A);
        const std::string r = rtf::FromMarkdown(
            md::Parse("# Title\n\nSome **bold** [link](https://x.y/\"q\") and `code`.\n\n```python\ndef f(): pass\n```\n\n> quote\n\n| a |\n|---|\n| 1 |\n"),
            style);
        CHECK(r.rfind("{\\rtf1", 0) == 0 && r.back() == '}');
        CHECK(r.find("\\b Title") != npos && r.find("{\\b bold}") != npos);
        CHECK(r.find(R"(HYPERLINK "https://x.y/%22q%22 ")") != npos);
        CHECK(r.find("\\trowd") != npos && r.find("\\cell") != npos && r.find("\\row") != npos);
        CHECK(r.find("{\\cf") != npos && r.find("\\highlight") != npos);
        auto balanced = [](const std::string& t) {
            int depth = 0;
            for (size_t i = 0; i < t.size(); ++i) {
                if (t[i] == '\\') {
                    ++i;
                    continue;
                }
                if (t[i] == '{') ++depth;
                if (t[i] == '}' && --depth < 0) return false;
            }
            return depth == 0;
        };
        CHECK(balanced(r));
        CHECK(balanced(rtf::FromMarkdown(md::Parse("}{\\rtf1 x} \\par {\\field\n\n```\n}}}\n```\n[a](<}>)\n"), style)));
        const std::string code = rtf::FromCode("a: 1\nb: \"{x}\"\n", "yaml", style);
        CHECK(code.find("\\par") != npos && code.find("\\{x\\}") != npos && balanced(code));
        // High contrast: no colours for tokens.
        const rtf::Style contrast = rtf::ThemeStyle("highContrast", 0xFFFFFF, 0xC0C0C0, 0x000000);
        CHECK(!contrast.colourTokens && rtf::FromCode("a: 1\n", "yaml", contrast).find("{\\cf") == npos);
    }

    // What Detect read, for the text view.
    {
        Parsed p = Detect("PS> cmd\n{\"a\": 1}\nPS> ");
        CHECK(p.format == Format::Json && p.source == "{\"a\": 1}");
        p = Detect("```yaml\na: 1\nb: 2\n```\n");
        CHECK(p.format == Format::Yaml && p.source == "a: 1\nb: 2");
        p = Detect("# T\n\ntext here\n\n- a\n");
        CHECK(p.format == Format::Markdown && p.source.find("text here") != npos);
    }
}

static void TestInspector() {
    using namespace tn::inspect;
    Node n;
    std::string error;
    CHECK(ParseJson(R"({"b": 1, "a": [true, null, "x\u00e9\ud83d\ude00"], "c": {"d": -1.5e3}})", n, &error));
    CHECK(n.kind == Node::Object && n.children.size() == 3 && n.children[0].key == "b");  // order kept
    CHECK(n.children.size() == 3 && n.children[1].children.size() == 3 && n.children[1].children[2].value == "x\xC3\xA9\xF0\x9F\x98\x80");
    CHECK(n.children.size() == 3 && n.children[2].children[0].kind == Node::Number && n.children[2].children[0].value == "-1.5e3");
    for (const char* bad : {"{", "[1,]", "{\"a\" 1}", "01", "\"\\q\"", "[1] x", "{'a': 1}", "nul"}) CHECK(!ParseJson(bad, n));
    CHECK(ToJson(n, 0).empty() == false);
    CHECK(ParseJson(R"({"a":[1,{"b":"q\""}],"e":{}})", n) && ToJson(n, 0) == R"({"a":[1,{"b":"q\""}],"e":{}})");
    CHECK(ToJson(n, 2) == "{\n  \"a\": [\n    1,\n    {\n      \"b\": \"q\\\"\"\n    }\n  ],\n  \"e\": {}\n}");

    // YAML: mappings, sequences (also level with their key), flow, scalars of each kind, block scalars, comments.
    const char* yaml =
        "# a comment\n"
        "apiVersion: v1\n"
        "kind: Pod\n"
        "metadata:\n"
        "  name: web   # trailing comment\n"
        "  labels: {app: web, tier: \"front end\"}\n"
        "spec:\n"
        "  containers:\n"
        "  - name: nginx\n"
        "    image: 'nginx:1.25'\n"
        "    ports:\n"
        "      - containerPort: 80\n"
        "        protocol: TCP\n"
        "  replicas: 3\n"
        "  enabled: true\n"
        "  empty: ~\n"
        "  tags: [a, b, 'c d']\n"
        "script: |\n"
        "  echo one\n"
        "  echo two\n"
        "folded: >-\n"
        "  one\n"
        "  two\n"
        "url: http://example.com:8080/x\n";
    error.clear();
    CHECK(ParseYaml(yaml, n, &error));
    if (!error.empty()) std::printf("  yaml error: %s\n", error.c_str());
    CHECK(n.kind == Node::Object && n.children.size() == 7);
    if (n.children.size() == 7) {
        const Node& meta = n.children[2];
        CHECK(n.children[0].key == "apiVersion" && n.children[0].value == "v1" && n.children[6].key == "url");
        CHECK(meta.key == "metadata" && meta.children.size() == 2 && meta.children[0].key == "name" && meta.children[0].value == "web");
        CHECK(meta.children.size() == 2 && meta.children[1].children.size() == 2 && meta.children[1].children[1].value == "front end" &&
              meta.children[1].children[1].key == "tier");
        const Node& spec = n.children[3];
        CHECK(spec.children.size() == 5 && spec.children[0].kind == Node::Array && spec.children[0].children.size() == 1);
        if (spec.children.size() == 5 && spec.children[0].children.size() == 1) {
            const Node& c = spec.children[0].children[0];
            CHECK(c.kind == Node::Object && c.children.size() == 3 && c.children[1].value == "nginx:1.25");
            CHECK(c.children.size() == 3 && c.children[2].children.size() == 1 && c.children[2].children[0].children.size() == 2 &&
                  c.children[2].children[0].children[0].kind == Node::Number);
            CHECK(spec.children[1].kind == Node::Number && spec.children[2].kind == Node::Bool && spec.children[3].kind == Node::Null);
            CHECK(spec.children[4].children.size() == 3 && spec.children[4].children[2].value == "c d");
        }
        CHECK(n.children[4].value == "echo one\necho two\n" && n.children[5].value == "one two");
        CHECK(n.children[6].value == "http://example.com:8080/x");
    }
    CHECK(ParseYaml("- a\n- b: 1\n  c: 2\n- - x\n  - y\n", n) && n.kind == Node::Array && n.children.size() == 3 &&
          n.children[1].children.size() == 2 && n.children[2].children.size() == 2);
    CHECK(ParseYaml("---\na: 1\n---\nb: 2\n", n) && n.kind == Node::Array && n.children.size() == 2);
    CHECK(!ParseYaml("a: 1\n  b: 2\n", n));
    CHECK(!ParseYaml("a: 1\nnot a mapping line\n", n));

    // Delimited tables: quotes, commas and line breaks in them, and Markdown's pipes.
    Table t;
    CHECK(ParseDelimited("name,age,note\r\nAnn,31,\"likes \"\"tea\"\", and cake\"\r\nBo,4,\"two\nlines\"\r\n", ',', t));
    CHECK(t.header.size() == 3 && t.rows.size() == 2 && t.rows[0][2] == "likes \"tea\", and cake" && t.rows[1][2] == "two\nlines");
    CHECK(!ParseDelimited("a,b\n1,2,3\n", ',', t));
    CHECK(ParseDelimited("| a | b |\n|---|:-:|\n| 1 | 2 |\n", '|', t) && t.header[1] == "b" && t.rows.size() == 1 && t.rows[0][0] == "1");

    // Tables lined up in columns: docker ps, and PowerShell's dashes.
    CHECK(ParseColumns("CONTAINER ID   IMAGE          STATUS\n"
                       "9b2539a00cd8   bolandl/web    Up 5 minutes\n"
                       "5a9b5385d897   alpine:3       Exited (0) 2 hours ago\n", t));
    CHECK(t.header.size() == 3 && t.header[0] == "CONTAINER ID" && t.rows.size() == 2 && t.rows[1][2] == "Exited (0) 2 hours ago");
    CHECK(ParseColumns("Name       Id  SI ProcessName\n"
                       "----       --  -- -----------\n"
                       "explorer 4321   1 explorer\n"
                       "pwsh       12   1 pwsh\n", t));
    CHECK(t.header.size() == 4 && t.rows.size() == 2 && t.rows[0][0] == "explorer" && t.rows[0][1] == "4321" &&
          t.rows[1][1] == "12" && t.rows[0][3] == "explorer");
    CHECK(!ParseColumns("just some words here\nand some more of them\n", t));

    // Which it is.
    Parsed p = Detect("PS C:\\> kubectl get pods -o json\n{\n  \"items\": [{\"name\": \"a\"}, {\"name\": \"b\", \"x\": 1}]\n}\nPS C:\\> ");
    CHECK(p.format == Format::Json && p.skippedBefore == 1 && p.skippedAfter == 1 && p.tree.children.size() == 1);
    CHECK(p.hasTable && p.tablePath == ".items" && p.table.header.size() == 2 && p.table.rows.size() == 2);
    p = Detect("[{\"name\": \"a\", \"n\": 1}, {\"name\": \"b\", \"m\": true}]");
    CHECK(p.format == Format::Json && p.hasTable && p.table.header.size() == 3 && p.table.rows.size() == 2 && p.table.rows[1][2] == "true");
    p = Detect("{\"a\": 1}\n{\"a\": 2}\n{\"a\": 3}\n");
    CHECK(p.format == Format::JsonLines && p.tree.children.size() == 3 && p.hasTable);
    CHECK(Pretty(p) == "{\n  \"a\": 1\n}\n{\n  \"a\": 2\n}\n{\n  \"a\": 3\n}\n");
    CHECK(Pretty(Detect("{\"b\":[1,2.50],\"c\":null}")) == "{\n  \"b\": [\n    1,\n    2.50\n  ],\n  \"c\": null\n}");
    CHECK(Pretty(Detect("a,b\n1,2\n")).empty());
    // A long line of quotes is read in one pass (it was a minute's work when each quote looked at all before it).
    CHECK(Detect("x" + std::string(1u << 20, '"')).format == Format::None);

    // Variable dumps: Python, Node and PHP, read and laid out.
    {
        std::string lang;
        const std::string py = "{'name': 'web', 'ports': [80, 443], 'env': {'DEBUG': True, 'PATH': '/usr/bin:/bin'}, 'owner': None, 'tags': ['a', 'b']}";
        CHECK(ReadDump(py, lang) && lang == "python");
        CHECK(PrettyDump(py, lang) ==
              "{\n  'name': 'web',\n  'ports': [80, 443],\n  'env': {'DEBUG': True, 'PATH': '/usr/bin:/bin'},\n  'owner': None,\n  'tags': ['a', 'b']\n}");
        p = Detect("print(d)\n" + py + "\n");
        CHECK(p.format == Format::Dump && p.language == "python" && p.skippedBefore == 1 && Pretty(p) == PrettyDump(py, "python"));
        CHECK(ReadDump("Counter({'a': 2, 'b': 1})", lang) && lang == "python");
        CHECK(ReadDump("['it''s', \"Bob's\"]", lang) && lang == "python");

        const std::string js = "{ name: 'web', ports: [ 80, 443 ], env: { DEBUG: true, PATH: '/usr/bin:/bin' }, owner: undefined, fn: [Function: run] }";
        CHECK(ReadDump(js, lang) && lang == "js");
        CHECK(PrettyDump(js, lang) ==
              "{\n  name: 'web',\n  ports: [ 80, 443 ],\n  env: { DEBUG: true, PATH: '/usr/bin:/bin' },\n  owner: undefined,\n  fn: [Function: run]\n}");
        CHECK(ReadDump("Map(2) { 'a' => 1, 'b' => 2 }", lang) && lang == "js");
        CHECK(ReadDump("Server { port: 80 }", lang) && lang == "js");

        const std::string printR = "Array ( [name] => web [ports] => Array ( [0] => 80 [1] => 443 ) [owner] => O'Brien [env] => Array ( [DEBUG] => 1 ) )";
        CHECK(ReadDump(printR, lang) && lang == "php");
        CHECK(PrettyDump(printR, lang) ==
              "Array (\n  [name] => web\n  [ports] => Array ( [0] => 80 [1] => 443 )\n  [owner] => O'Brien\n  [env] => Array ( [DEBUG] => 1 )\n)");
        const std::string varDump = "array(3) {\n  [\"name\"]=>\n  string(3) \"web\"\n  [\"port\"]=>\n  int(80)\n  [\"tags\"]=>\n  array(2) {\n    [0]=>\n    string(1) \"a\"\n    [1]=>\n    string(1) \"b\"\n  }\n}\n";
        CHECK(ReadDump(varDump, lang) && lang == "php");
        CHECK(PrettyDump(varDump, lang) ==
              "array(3) {\n  [\"name\"]=> string(3) \"web\"\n  [\"port\"]=> int(80)\n  [\"tags\"]=> array(2) { [0]=> string(1) \"a\" [1]=> string(1) \"b\" }\n}");
        const std::string varExport = "array (\n  'name' => 'web',\n  'ports' => \n  array (\n    0 => 80,\n    1 => 443,\n  ),\n)";
        CHECK(ReadDump(varExport, lang) && lang == "php");
        CHECK(PrettyDump(varExport, lang) == "array ( 'name' => 'web', 'ports' => array ( 0 => 80, 1 => 443, ), )");

        // Not dumps: plain text with brackets, unbalanced brackets, JSON (read as JSON first).
        CHECK(!ReadDump("hello (world)", lang) && !ReadDump("{'a': [1, 2}", lang) && !ReadDump("(1, 2)", lang));
        CHECK(Detect("{\"a\": null}").format == Format::Json);
        CHECK(Detect(std::string(300, '[')).format != Format::Dump);
        // PHP's lines such as "[1] => 443" aren't taken for JSON; JSON with true in it, after a prompt, stays JSON.
        p = Detect("C:\\> php -r \"print_r($a);\"\nArray\n(\n    [name] => web\n    [ports] => Array\n        (\n            [0] => 80\n            [1] => 443\n        )\n\n)\nC:\\>");
        CHECK(p.format == Format::Dump && p.language == "php" && p.skippedBefore == 1 && p.skippedAfter == 1);
        p = Detect(varDump);
        CHECK(p.format == Format::Dump && p.language == "php");
        // A bracket that would fit alone, but not after its key, opens lines.
        CHECK(PrettyDump("{'a-rather-long-key-name-here': {'DEBUG': True, 'PATH': '/usr/bin:/bin:/usr/local'}}", "python") ==
              "{\n  'a-rather-long-key-name-here': {\n    'DEBUG': True,\n    'PATH': '/usr/bin:/bin:/usr/local'\n  }\n}");
        // Deep in brackets, with a lot inside: each level is laid out once, not again for each one around it.
        std::string deep = "None";
        for (int k = 0; k < 20000; ++k) deep += ", 1";
        const std::string laid = PrettyDump(std::string(200, '[') + deep + std::string(200, ']'), "python");
        CHECK(std::count(laid.begin(), laid.end(), '\n') == 200 + 20001 + 199 && laid.size() > 2 && laid.substr(laid.size() - 2) == "\n]");
        p = Detect("PS C:\\> get-thing\n{\"a\": true, \"b\": [1, 2]}\nPS C:\\> ");
        CHECK(p.format == Format::Json && p.skippedBefore == 1);
    }
    p = Detect("a,b\n1,2\n");
    CHECK(p.format == Format::Delimited && p.delimiter == ',');
    p = Detect("a\tb\tc\n1\t2\t3\n");
    CHECK(p.format == Format::Delimited && p.delimiter == '\t' && p.table.header.size() == 3);
    p = Detect(yaml);
    CHECK(p.format == Format::Yaml);
    p = Detect("NAME    READY   STATUS\nweb-1   1/1     Running\n");
    CHECK(p.format == Format::Columns && p.table.rows.size() == 1);
    // With a prompt and command before, and the next prompt after.
    p = Detect("PS C:\\> Get-Content x.yaml\nname: web\nreplicas: 3\nPS C:\\> ");
    CHECK(p.format == Format::Yaml && p.skippedBefore == 1 && p.skippedAfter == 1 && p.tree.children.size() == 2);
    p = Detect("a,b,c\n1,2,3\n4,5,6\nuser@host:~$ ");
    CHECK(p.format == Format::Delimited && p.table.rows.size() == 2 && p.skippedAfter == 1);
    p = Detect("\nName   Id\n----   --\npwsh   12\n\n\nPS C:\\> ");
    CHECK(p.format == Format::Columns && p.table.rows.size() == 1 && p.table.rows[0][1] == "12");
    // Markdown: sections by heading, paragraphs, nested lists, code, quotes and tables.
    const char* md =
        "# Termi-nous\n"
        "A terminal for Windows.\n"
        "It runs **plugins**.\n"
        "\n"
        "## Install\n"
        "- Download it\n"
        "- Run it\n"
        "  - as you\n"
        "  - or not\n"
        "\n"
        "```powershell\n"
        "winget install x\n"
        "# not a heading\n"
        "```\n"
        "\n"
        "## Plugins\n"
        "| Name | File |\n"
        "|------|:----:|\n"
        "| SSH | ssh.dll |\n"
        "| A \\| B | ab.dll |\n"
        "\n"
        "> Quoted\n"
        "> text\n"
        "\n"
        "Usage\n"
        "-----\n"
        "Done.\n";
    MarkdownSigns signs;
    {
        std::string deep;
        for (int i = 0; i < 5000; ++i) deep += std::string(static_cast<size_t>(i), ' ') + "- x\n";
        Node tree;
        CHECK(ParseMarkdown(deep, tree));
        int depth = 0;
        for (const Node* at = &tree; !at->children.empty(); at = &at->children.back()) ++depth;
        CHECK(depth < 100);
    }
    CHECK(ParseMarkdown(md, n, &signs) && signs.headings == 4 && signs.fences == 1 && signs.tables == 1);
    CHECK(n.children.size() == 1 && n.children[0].key == "Termi-nous");
    if (n.children.size() == 1 && n.children[0].children.size() == 4) {
        const Node& top = n.children[0];
        CHECK(top.children[0].key == "paragraph" && top.children[0].value == "A terminal for Windows. It runs **plugins**.");
        const Node& install = top.children[1];
        CHECK(install.key == "Install" && install.children.size() == 2 && install.children[0].kind == Node::Array);
        CHECK(install.children[0].children.size() == 2 && install.children[0].children[1].kind == Node::Array &&
              install.children[0].children[1].children.size() == 3);
        CHECK(install.children[1].key == "code (powershell)" && install.children[1].value == "winget install x\n# not a heading");
        const Node& plugins = top.children[2];
        CHECK(plugins.key == "Plugins" && plugins.children.size() == 2 && plugins.children[0].key == "table" &&
              plugins.children[0].children.size() == 2 && plugins.children[0].children[1].children[0].value == "A | B");
        CHECK(plugins.children[1].key == "quote" && plugins.children[1].value == "Quoted text");
        CHECK(top.children[3].key == "Usage" && top.children[3].children.size() == 1);
    }
    p = Detect(md);
    CHECK(p.format == Format::Markdown && p.hasTable && p.tablePath == ".\"Termi-nous\".Plugins.table" &&
          p.table.header.size() == 2 && p.table.rows.size() == 2);
    // A YAML file with a comment at the top is still YAML; one heading and a paragraph is Markdown.
    CHECK(Detect("# settings\nname: web\nreplicas: 3\n").format == Format::Yaml);
    CHECK(Detect("# Notes\nSome words here.\nAnd more of them.\n").format == Format::Markdown);
    p = Detect(std::string(md) + "PS C:\\Users> ");
    CHECK(p.format == Format::Markdown && p.skippedAfter == 1 && p.tree.children.size() == 1 &&
          p.tree.children[0].children.size() == 4 && p.tree.children[0].children[3].children.size() == 1);
    CHECK(Detect("Error: the thing failed").format == Format::None);
    CHECK(Detect("hello world\nthis is just text\n").format == Format::None);
    CHECK(Detect("a,b\n1,2\n", Format::Yaml).format == Format::None);
    // One fenced code block, as an AI agent prints a file: what is inside it, by the fence's language.
    const char* fenced =
        "```yaml\n"
        "# ==========\n"
        "#  aider configuration\n"
        "# ==========\n"
        "\n"
        "# ---- Model / endpoint ----------\n"
        "model: openai/qwen4-35b-a3b\n"
        "weak-model: openai/qwen4-35b-a3b\n"
        "openai-api-base: http://127.0.0.1:8080/v1\n"
        "# that fail to apply, try: udiff | whole | search/replace | patch\n"
        "edit-format: diff\n"
        "map-tokens: 1024\n"
        "auto-commits: true\n"
        "# commands: [\"/test\", \"/lint\"]   # custom slash commands\n"
        "```\n";
    p = Detect(fenced);
    CHECK(p.format == Format::Yaml && p.fence == "yaml" && p.tree.kind == Node::Object && p.tree.children.size() == 6 &&
          p.tree.children[2].key == "openai-api-base" && p.tree.children[2].value == "http://127.0.0.1:8080/v1");
    // The selection stopping short of the closing fence, and asked for as YAML.
    p = Detect(std::string(fenced, std::strlen(fenced) - 4), Format::Yaml);
    CHECK(p.format == Format::Yaml && p.tree.children.size() == 6);
    // Asked for as Markdown: one block of code.
    p = Detect(fenced, Format::Markdown);
    CHECK(p.format == Format::Markdown && p.fence.empty() && p.tree.children.size() == 1 &&
          p.tree.children[0].key == "code (yaml)");
    // No language: read as whatever is inside; plain text in a fence is Markdown.
    p = Detect("```\n[{\"a\": 1}, {\"a\": 2}]\n```");
    CHECK(p.format == Format::Json && p.fence == "code" && p.hasTable);
    p = Detect("```\nhello world\nthis is just text\n```\n");
    CHECK(p.format == Format::Markdown && p.fence.empty());
    // Two blocks are Markdown's, not the first block's.
    p = Detect("```yaml\na: 1\nb: 2\n```\n\n```powershell\naider --model x\n```\n");
    CHECK(p.format == Format::Markdown && p.tree.children.size() == 2);
    // A whole answer with the fenced YAML under a heading is Markdown.
    p = Detect(std::string("## `.aider.conf.yml`\n\n") + fenced + "\n## Running it\n\nRun aider.\n");
    CHECK(p.format == Format::Markdown);

    // Paths, labels and comparing cells.
    CHECK(ParseJson(R"({"items": [{"odd key": 1}], "_ok": 2})", n));
    CHECK(PathStep(n, 0) == ".items" && PathStep(n.children[0], 0) == "[0]" && PathStep(n.children[0].children[0], 0) == ".\"odd key\"");
    CHECK(Label(n.children[0], "items") == "items [1]" && Label(n.children[1], "_ok") == "_ok: 2");
    Node s;
    s.kind = Node::String;
    s.value = "two\nlines";
    CHECK(Label(s, "x") == "x: \"two\\nlines\"" && ValueText(s) == "two\nlines");
    CHECK(CompareCells("9", "10") < 0 && CompareCells("b", "A") > 0 && CompareCells("1.5", "1.5") == 0);
    CHECK(Contains("Running", "RUN") && !Contains("abc", "x"));
}

// File transfers: each protocol's sender against its receiver, in memory, with time simulated.
static bool RunTransfer(xfer::Transfer& tx, xfer::Transfer& rx, long corruptAt = -1) {
    uint64_t now = 0;
    tx.Start(now);
    rx.Start(now);
    size_t sent = 0;
    for (int step = 0; step < 400000; ++step) {
        std::string a = tx.TakeOutgoing();
        if (corruptAt >= 0 && sent <= static_cast<size_t>(corruptAt) && static_cast<size_t>(corruptAt) < sent + a.size()) {
            a[static_cast<size_t>(corruptAt) - sent] ^= 0x55;
            corruptAt = -1;
        }
        sent += a.size();
        if (!a.empty()) rx.Received(a.data(), a.size(), now);
        const std::string b = rx.TakeOutgoing();
        if (!b.empty()) tx.Received(b.data(), b.size(), now);
        if (a.empty() && b.empty()) {
            now += 500;
            tx.Tick(now);
            rx.Tick(now);
        } else {
            now += 1;
        }
        if (tx.status().finished && rx.status().finished) {
            if (!tx.status().ok || !rx.status().ok)
                std::printf("  transfer: %s / %s\n", tx.status().message.c_str(), rx.status().message.c_str());
            return tx.status().ok && rx.status().ok;
        }
    }
    std::printf("  transfer didn't finish: %s / %s\n", tx.status().message.c_str(), rx.status().message.c_str());
    return false;
}

static std::string ReadAll(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

static void TestFileTransfer() {
    namespace fs = std::filesystem;
    CHECK(xfer::Crc16("123456789", 9) == 0x31C3);
    CHECK(xfer::Crc32("123456789", 9) == 0xCBF43926u);
    CHECK(xfer::SafeFileName("../../etc/passwd") == "passwd" && xfer::SafeFileName("C:\\x\\con.txt") == "_con.txt");
    CHECK(xfer::SafeFileName("a<b>c?.txt") == "abc.txt" && xfer::SafeFileName("...") == "received.bin" &&
          xfer::SafeFileName("") == "received.bin" && xfer::SafeFileName("LPT1") == "_LPT1");
    CHECK(IsDeviceName("con") && IsDeviceName("NUL.txt") && IsDeviceName("com1 .log") && !IsDeviceName("console") && !IsDeviceName("com10"));
    CHECK(xfer::HexLines("Hello\r\n", 7) == "48 65 6C 6C 6F 0D 0A " + std::string(27, ' ') + " Hello..\r\n");
    CHECK(xfer::LooksLikeZmodemSend("rz\r**\x18" "B00000000000000\r\x8a\x11") && !xfer::LooksLikeZmodemSend("hello"));
    CHECK(xfer::LooksLikeZmodemReceive("**\x18" "B0100000023be50\r\x8a\x11"));

    const fs::path root = fs::temp_directory_path() / "tn_transfer_test";
    std::error_code ec;
    fs::remove_all(root, ec);
    const fs::path from = root / "from", to = root / "to";
    fs::create_directories(from);
    fs::create_directories(to);
    auto make = [&](const char* name, size_t size, unsigned seed) {
        std::string data(size, '\0');
        for (size_t i = 0; i < size; ++i) data[i] = static_cast<char>((i * 131 + seed * 7 + (i >> 5)) & 0xFF);
        // Every byte the protocols treat specially.
        const char special[] = {0x18, 0x10, 0x11, 0x13, 0x0D, static_cast<char>(0x8D), static_cast<char>(0xFF), 0x7F, 0x1A, 0x2A};
        for (size_t i = 0; i < sizeof(special) && i < size; ++i) data[i] = special[i];
        if (size) data[size - 1] = 0x42;  // XMODEM can't tell trailing SUBs from padding
        std::ofstream(from / name, std::ios::binary).write(data.data(), static_cast<std::streamsize>(data.size()));
        return from / name;
    };
    const fs::path a = make("a.bin", 3 * 1024 + 5, 1), empty = make("empty.txt", 0, 2), one = make("one.bin", 1, 3),
                   big = make("big file.bin", 100 * 1024 + 77, 4);
    auto same = [&](const fs::path& sent, const fs::path& got) { return fs::exists(got) && ReadAll(sent) == ReadAll(got); };
    xfer::ReceiveOptions options;
    options.folder = to;

    // XMODEM with CRC, and with 1K blocks; then the same name again, which isn't overwritten.
    {
        auto tx = xfer::MakeSender(xfer::Protocol::XModem, {a});
        options.xmodemName = "x.bin";
        auto rx = xfer::MakeReceiver(xfer::Protocol::XModem, options);
        CHECK(RunTransfer(*tx, *rx) && same(a, to / "x.bin"));
        auto tx2 = xfer::MakeSender(xfer::Protocol::XModem1K, {big});
        auto rx2 = xfer::MakeReceiver(xfer::Protocol::XModem, options);
        CHECK(RunTransfer(*tx2, *rx2, 5000) && same(big, to / "x (2).bin"));
        // A name chosen in the save box, which asked before replacing: the file itself is replaced.
        xfer::ReceiveOptions chosen = options;
        chosen.replaceXmodem = true;
        auto tx3 = xfer::MakeSender(xfer::Protocol::XModem, {a});
        auto rx3 = xfer::MakeReceiver(xfer::Protocol::XModem, chosen);
        CHECK(RunTransfer(*tx3, *rx3) && same(a, to / "x.bin") && !fs::exists(to / "x (3).bin"));
        options.xmodemName = "xmodem.bin";
    }
    // A checksum receiver (NAK rather than 'C'): 128 bytes, number, inverse and a one-byte sum.
    {
        auto tx = xfer::MakeSender(xfer::Protocol::XModem, {a});
        tx->Start(0);
        tx->Received("\x15", 1, 1);
        const std::string first = tx->TakeOutgoing();
        CHECK(first.size() == 132 && first[0] == 0x01 && first[1] == 1 && static_cast<uint8_t>(first[2]) == 254);
    }
    // YMODEM: a batch, with names, an empty file and one of a byte.
    {
        fs::remove_all(to, ec);
        fs::create_directories(to);
        auto tx = xfer::MakeSender(xfer::Protocol::YModem, {a, empty, one, big});
        auto rx = xfer::MakeReceiver(xfer::Protocol::YModem, options);
        CHECK(RunTransfer(*tx, *rx, 9000));
        CHECK(same(a, to / "a.bin") && same(empty, to / "empty.txt") && same(one, to / "one.bin") && same(big, to / "big file.bin"));
        CHECK(rx->status().files == 4 && rx->written().size() == 4);
    }
    // ZMODEM with CRC-32, a damaged byte mid-stream, then CRC-16.
    {
        fs::remove_all(to, ec);
        fs::create_directories(to);
        auto tx = xfer::MakeSender(xfer::Protocol::ZModem, {a, empty, one, big});
        auto rx = xfer::MakeReceiver(xfer::Protocol::ZModem, options);
        CHECK(RunTransfer(*tx, *rx, 20000));
        CHECK(same(a, to / "a.bin") && same(empty, to / "empty.txt") && same(one, to / "one.bin") && same(big, to / "big file.bin"));
        CHECK(rx->status().files == 4 && tx->status().files == 4);
        fs::remove_all(to, ec);
        fs::create_directories(to);
        xfer::ReceiveOptions crc16 = options;
        crc16.crc32 = false;
        auto tx2 = xfer::MakeSender(xfer::Protocol::ZModem, {big});
        auto rx2 = xfer::MakeReceiver(xfer::Protocol::ZModem, crc16);
        CHECK(RunTransfer(*tx2, *rx2, 3000) && same(big, to / "big file.bin"));
        // What rz really sends first, byte for byte.
        auto rx3 = xfer::MakeReceiver(xfer::Protocol::ZModem, options);
        rx3->Start(0);
        CHECK(rx3->TakeOutgoing() == "**\x18" "B0100000023be50\r\x8a\x11");
    }
    // Cancelling: the other side stops when five CANs arrive.
    {
        auto tx = xfer::MakeSender(xfer::Protocol::ZModem, {big});
        auto rx = xfer::MakeReceiver(xfer::Protocol::ZModem, options);
        tx->Start(0);
        rx->Start(0);
        tx->Cancel("Stopped here.");
        const std::string out = tx->TakeOutgoing();
        rx->Received(out.data(), out.size(), 1);
        CHECK(tx->status().finished && !tx->status().ok && rx->status().finished && !rx->status().ok);
    }
    // A receiver that never hears anything gives up.
    {
        auto rx = xfer::MakeReceiver(xfer::Protocol::YModem, options);
        rx->Start(0);
        for (uint64_t t = 0; t < 60000 && !rx->status().finished; t += 500) rx->Tick(t);
        CHECK(rx->status().finished && !rx->status().ok);
    }
    fs::remove_all(root, ec);
}

// Folding command output: which lines go, the rows shown, and finding a line among them.
static void TestFolds() {
    // Commands at 10 (output 11-19), 20 (output 21-21) and 30 (output 31-39), and one still running at 40.
    std::vector<CommandMark> marks(4);
    marks[0] = {10, 10, 11, 20, 0};
    marks[1] = {20, 20, 21, 22, 0};
    marks[2] = {30, 30, 31, 40, 1};
    marks[3] = {40, 40, 41, -1, -1};
    CHECK(Foldable(marks[0]) && !Foldable(marks[1]) && !Foldable(marks[3]));  // one line isn't worth folding
    auto ranges = FoldRanges(marks, {10, 30, 40}, 0, 50);
    CHECK(ranges.size() == 2 && ranges[0].start == 11 && ranges[0].length == 9 && ranges[1].start == 31 && ranges[1].length == 9);
    CHECK(ViewLineCount(0, 50, ranges) == 50 - 8 - 8);
    // From row 9: line 9, 10, the placeholder for 11-19, 20, 21...
    auto rows = ViewRowsFrom(9, 6, 0, 50, ranges);
    CHECK(rows.size() == 6 && rows[0].line == 9 && rows[1].line == 10 && rows[2].hidden == 9 && rows[2].prompt == 10 &&
          rows[3].line == 20 && rows[4].line == 21 && rows[5].line == 22);
    // Starting on a placeholder, and running past the end.
    rows = ViewRowsFrom(11, 3, 0, 50, ranges);
    CHECK(rows.size() == 3 && rows[0].hidden == 9 && rows[1].line == 20);
    rows = ViewRowsFrom(30, 10, 0, 50, ranges);
    CHECK(rows.size() == 4 && rows.back().line == 49);
    CHECK(ViewIndexOf(5, 0, ranges) == 5 && ViewIndexOf(15, 0, ranges) == 11 && ViewIndexOf(20, 0, ranges) == 12 &&
          ViewIndexOf(35, 0, ranges) == 23 && ViewIndexOf(45, 0, ranges) == 29);
    // Only what is still there: a fold that starts above the first line is cut to it.
    ranges = FoldRanges(marks, {10}, 15, 50);
    CHECK(ranges.size() == 1 && ranges[0].start == 15 && ranges[0].length == 5);
    CHECK(FoldRanges(marks, {}, 0, 50).empty());

    // A shell that marks prompts and commands but not output (no C): output starts on the line after the command.
    Terminal t(40, 10);
    t.Feed("\x1b]133;A\x07$ \x1b]133;B\x07ls\r\none\r\ntwo\r\nthree\r\n\x1b]133;D;0\x07\x1b]133;A\x07$ \x1b]133;B\x07");
    CHECK(t.commandMarks().size() == 2 && t.commandMarks()[0].commandLine == 0 && t.commandMarks()[0].outputLine == 1 &&
          t.commandMarks()[0].endLine == 4 && t.commandMarks()[0].exitCode == 0);
    // Clearing the screen (cls; 1..3) takes the marks on it with it: nothing is left to fold wrongly, and the D that
    // follows doesn't move an earlier command's end.
    t.Feed("cls; x\r\n\x1b[2J\x1b[H1\r\n2\r\n3\r\n\x1b]133;D;0\x07\x1b]133;A\x07$ ");
    CHECK(t.commandMarks().size() == 1 && t.commandMarks()[0].promptLine >= t.screenTop());
    CHECK(t.commandMarks().size() == 1 && t.commandMarks()[0].commandLine < 0 && t.commandMarks()[0].endLine < 0);
    // Prompts are counted all the same, for telling when a command typed by the assistant has finished.
    CHECK(t.promptCount() == 3 && t.lastExitCode() == 0);

    // Shell integration: PowerShell's prompt wrapped, Command Prompt's PROMPT, and nothing for anything else.
    Profile p;
    p.shellIntegration = true;
    p.commandLine = "powershell.exe -NoLogo";
    Profile q = WithShellIntegration(p, "");
    CHECK(q.commandLine.rfind("powershell.exe -NoLogo -NoExit -EncodedCommand ", 0) == 0);
    p.commandLine = "\"C:\\Program Files\\PowerShell\\7\\pwsh.exe\" -NoLogo";
    CHECK(WithShellIntegration(p, "").commandLine.find("-EncodedCommand") != std::string::npos);
    p.commandLine = "pwsh.exe -NoLogo -Command Get-Date";
    CHECK(WithShellIntegration(p, "").commandLine == p.commandLine);
    p.commandLine = "pwsh -c ls";
    CHECK(WithShellIntegration(p, "").commandLine == p.commandLine);
    p.commandLine = "cmd.exe";
    q = WithShellIntegration(p, "[$T] $P$G");
    CHECK(q.environment.size() == 1 && q.environment[0].first == "PROMPT" &&
          q.environment[0].second.find("[$T] $P$G") != std::string::npos &&
          q.environment[0].second.find("$e]133;A$e\\") != std::string::npos);
    p.commandLine = "cmd.exe /c build.cmd";
    CHECK(WithShellIntegration(p, "").environment.empty());
    p.commandLine = "wsl.exe -d Ubuntu";
    CHECK(WithShellIntegration(p, "").commandLine == p.commandLine && WithShellIntegration(p, "").environment.empty());
    p.commandLine = "powershell.exe";
    p.shellIntegration = false;
    CHECK(WithShellIntegration(p, "").commandLine == "powershell.exe");
}

// The RDP plugin: addresses, saved hosts and Remote Desktop's command line.
static void TestRdp() {
    std::string host;
    int port = 0;
    CHECK(ParseRdpAddress("server01", host, port) && host == "server01" && port == 3389);
    CHECK(ParseRdpAddress(" 10.0.0.5:3390 ", host, port) && host == "10.0.0.5" && port == 3390);
    CHECK(ParseRdpAddress("[fe80::1%4]:3391", host, port) && host == "[fe80::1%4]" && port == 3391);
    CHECK(ParseRdpAddress("[::1]", host, port) && host == "[::1]" && port == 3389);
    for (const char* bad : {"", "host:", "host:0", "host:70000", "host:12a", "fe80::1", "-v", "a b", "a\"b", "[::1]:",
                            "[::1]x", "host/path", "/admin"})
        CHECK(!ParseRdpAddress(bad, host, port));
    CHECK(RdpAddress("pc", 3389) == "pc" && RdpAddress("pc", 3390) == "pc:3390");

    RdpHost h;
    h.name = "Build server";
    h.host = "build01.example.com";
    h.user = "EXAMPLE\\builder";
    CHECK(ValidateRdpHost(h).empty());
    h.host = "build 01";
    CHECK(!ValidateRdpHost(h).empty());
    h.host = "build01";
    h.port = 0;
    CHECK(!ValidateRdpHost(h).empty());
    h.port = 3389;
    h.user = "bad\"user";
    CHECK(!ValidateRdpHost(h).empty());
    h.user = "builder@example.com";
    h.admin = true;
    Json list = Json::MakeArray();
    list.push(RdpHostToJson(h));
    Json dup = RdpHostToJson(h);
    list.push(dup);  // the same name again: skipped
    Json broken = Json::MakeObject();
    broken.set("name", std::string("Broken"));
    broken.set("host", std::string("a b"));
    list.push(broken);
    std::vector<std::string> warnings;
    const auto hosts = LoadRdpHosts(list, &warnings);
    CHECK(hosts.size() == 1 && hosts[0] == h && warnings.size() == 2);
    CHECK(!RdpHostToJson(h).has("port") && RdpHostToJson(h)["admin"].asBool(false) && !RdpHostToJson(h).has("nla"));
    h.nla = false;
    Json one = Json::MakeArray();
    one.push(RdpHostToJson(h));
    CHECK(LoadRdpHosts(one, nullptr).size() == 1 && !LoadRdpHosts(one, nullptr)[0].nla);
    // A saved password to sign in with.
    CHECK(!RdpHostToJson(h).has("passwordFrom"));
    h.passwordFrom = "cred:rdp/build";
    CHECK(ValidateRdpHost(h).empty() && RdpHostToJson(h)["passwordFrom"].asString() == "cred:rdp/build");
    Json withPassword = Json::MakeArray();
    withPassword.push(RdpHostToJson(h));
    CHECK(LoadRdpHosts(withPassword, nullptr).size() == 1 && LoadRdpHosts(withPassword, nullptr)[0] == h);
    h.passwordFrom = "plain text";
    CHECK(!ValidateRdpHost(h).empty());
}

// VNC: addresses, saved hosts, and the RFB protocol against bytes written out by hand.
struct VncMemReader : RfbReader {
    std::string data;
    size_t at = 0;
    bool Read(void* p, size_t n) override {
        if (at + n > data.size()) return false;
        std::memcpy(p, data.data() + at, n);
        at += n;
        return true;
    }
};
struct VncMemWriter : RfbWriter {
    std::string data;
    bool Write(const void* p, size_t n) override {
        data.append(static_cast<const char*>(p), n);
        return true;
    }
};
static std::string VncU16(int v) { return std::string{static_cast<char>((v >> 8) & 0xFF), static_cast<char>(v & 0xFF)}; }
static std::string VncU32(uint32_t v) {
    return std::string{static_cast<char>(v >> 24), static_cast<char>((v >> 16) & 0xFF), static_cast<char>((v >> 8) & 0xFF),
                       static_cast<char>(v & 0xFF)};
}
static std::string VncPx(uint32_t rgb) {  // the 32-bit little-endian pixel asked for
    return std::string{static_cast<char>(rgb & 0xFF), static_cast<char>((rgb >> 8) & 0xFF),
                       static_cast<char>((rgb >> 16) & 0xFF), '\0'};
}
static std::string VncServerInit(int w, int h, const std::string& name) {
    return VncU16(w) + VncU16(h) + std::string(16, '\0') + VncU32(static_cast<uint32_t>(name.size())) + name;
}
static std::string VncRect(int x, int y, int w, int h, int32_t encoding) {
    return VncU16(x) + VncU16(y) + VncU16(w) + VncU16(h) + VncU32(static_cast<uint32_t>(encoding));
}

static void TestVnc() {
    std::string host;
    int port = 0;
    CHECK(ParseVncAddress("pc", host, port) && host == "pc" && port == 5900);
    CHECK(ParseVncAddress(" pc:1 ", host, port) && host == "pc" && port == 5901);
    CHECK(ParseVncAddress("10.0.0.9::5999", host, port) && host == "10.0.0.9" && port == 5999);
    CHECK(ParseVncAddress("[::1]:2", host, port) && host == "[::1]" && port == 5902);
    CHECK(ParseVncAddress("[::1]::6000", host, port) && host == "[::1]" && port == 6000);
    for (const char* bad : {"", "pc:", "pc:100", "pc::0", "pc::70000", "pc:::1", "pc:x", "a b", "-x", "[::1]x"})
        CHECK(!ParseVncAddress(bad, host, port));
    // A bare IPv6 address reads as VNC's host::port, as other VNC clients read it: IPv6 goes in brackets.
    CHECK(ParseVncAddress("fe80::1", host, port) && host == "fe80" && port == 1);
    for (const char* bad : {"fe80:::1"})
        CHECK(!ParseVncAddress(bad, host, port));
    CHECK(VncAddress("pc", 5900) == "pc" && VncAddress("pc", 5901) == "pc:1" && VncAddress("pc", 6000) == "pc::6000" &&
          VncAddress("pc", 5800) == "pc::5800");

    VncHost h;
    h.name = "Lab";
    h.host = "lab.example.com";
    h.port = 5901;
    h.viewOnly = true;
    CHECK(ValidateVncHost(h).empty());
    Json list = Json::MakeArray();
    list.push(VncHostToJson(h));
    list.push(VncHostToJson(h));  // the same name again: skipped
    std::vector<std::string> warnings;
    const auto hosts = LoadVncHosts(list, &warnings);
    CHECK(hosts.size() == 1 && hosts[0] == h && warnings.size() == 1);
    h.port = 5900;
    h.viewOnly = false;
    CHECK(!VncHostToJson(h).has("port") && !VncHostToJson(h).has("viewOnly") && !VncHostToJson(h).has("passwordFrom"));
    h.passwordFrom = "vault:lab-vnc";
    Json withPassword = Json::MakeArray();
    withPassword.push(VncHostToJson(h));
    CHECK(ValidateVncHost(h).empty() && LoadVncHosts(withPassword, nullptr).size() == 1 &&
          LoadVncHosts(withPassword, nullptr)[0].passwordFrom == "vault:lab-vnc");
    h.passwordFrom = "vault:";
    CHECK(!ValidateVncHost(h).empty());
    h.passwordFrom.clear();
    h.host = "a b";
    CHECK(!ValidateVncHost(h).empty());

    int minor = 0;
    CHECK(RfbClientVersion("RFB 003.008\n", &minor) == "RFB 003.008\n" && minor == 8);
    CHECK(RfbClientVersion("RFB 003.007\n", &minor) == "RFB 003.007\n" && minor == 7);
    CHECK(RfbClientVersion("RFB 003.003\n", &minor) == "RFB 003.003\n" && minor == 3);
    CHECK(RfbClientVersion("RFB 003.005\n", &minor) == "RFB 003.003\n" && minor == 3);
    CHECK(RfbClientVersion("RFB 003.889\n", &minor) == "RFB 003.008\n" && minor == 8);
    CHECK(RfbClientVersion("RFB 004.001\n", &minor) == "RFB 003.008\n");
    CHECK(RfbClientVersion("HTTP/1.1 200", &minor).empty());

    // DES: the textbook vector (key 133457799BBCDFF1), the key given as VNC gives it, each byte's bits reversed.
    {
        const uint8_t challenge[16] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF,
                                       0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF};
        const std::string key = "\xC8\x2C\xEA\x9E\xD9\x3D\xFB\x8F";
        uint8_t response[16] = {};
        CHECK(VncAuthResponse(challenge, key, response));
        const uint8_t expect[8] = {0x85, 0xE8, 0x13, 0x54, 0x0F, 0x0A, 0xB4, 0x05};
        CHECK(std::memcmp(response, expect, 8) == 0 && std::memcmp(response + 8, expect, 8) == 0);
        // Only the first 8 characters count.
        uint8_t a[16] = {}, b[16] = {};
        CHECK(VncAuthResponse(challenge, "password", a) && VncAuthResponse(challenge, "password123", b) &&
              std::memcmp(a, b, 16) == 0);
    }

    // Handshakes.
    {
        VncMemReader in;
        in.data = std::string("RFB 003.008\n") + '\x01' + '\x01' + VncU32(0) + VncServerInit(4, 2, "test");
        VncMemWriter out;
        RfbServerInfo info;
        std::string error;
        bool asked = false;
        auto ask = [&](std::string&) {
            asked = true;
            return true;
        };
        CHECK(RfbHandshake(in, out, ask, info, error) == RfbHandshakeResult::Ok);
        CHECK(!asked && info.width == 4 && info.height == 2 && info.name == "test");
        CHECK(out.data.compare(0, 14, std::string("RFB 003.008\n") + '\x01' + '\x01') == 0);
        CHECK(out.data.size() == 14 + RfbSetPixelFormat().size() + RfbSetEncodings().size() + 10);
    }
    {
        std::string challenge;
        for (int i = 0; i < 16; ++i) challenge += static_cast<char>(i * 7);
        VncMemReader in;
        in.data = std::string("RFB 003.008\n") + '\x02' + '\x13' + '\x02' + challenge + VncU32(0) + VncServerInit(8, 8, "");
        VncMemWriter out;
        RfbServerInfo info;
        std::string error;
        CHECK(RfbHandshake(in, out, [](std::string& p) { p = "pw"; return true; }, info, error) == RfbHandshakeResult::Ok);
        uint8_t expect[16];
        CHECK(VncAuthResponse(reinterpret_cast<const uint8_t*>(challenge.data()), "pw", expect));
        CHECK(out.data[12] == '\x02' && out.data.compare(13, 16, std::string(reinterpret_cast<char*>(expect), 16)) == 0);
    }
    {
        VncMemReader in;
        in.data = std::string("RFB 003.008\n") + '\x01' + '\x02' + std::string(16, 'c') + VncU32(1) + VncU32(3) + "bad";
        VncMemWriter out;
        RfbServerInfo info;
        std::string error;
        CHECK(RfbHandshake(in, out, [](std::string& p) { p = "no"; return true; }, info, error) ==
              RfbHandshakeResult::WrongPassword);
        CHECK(error.find("bad") != std::string::npos);
    }
    {
        VncMemReader in;  // 3.3: the server picks; no result after "none"
        in.data = std::string("RFB 003.003\n") + VncU32(1) + VncServerInit(2, 2, "old");
        VncMemWriter out;
        RfbServerInfo info;
        std::string error;
        CHECK(RfbHandshake(in, out, nullptr, info, error) == RfbHandshakeResult::Ok && info.name == "old");
    }
    {
        VncMemReader in;
        in.data = std::string("RFB 003.008\n") + '\x01' + '\x13';
        VncMemWriter out;
        RfbServerInfo info;
        std::string error;
        CHECK(RfbHandshake(in, out, nullptr, info, error) == RfbHandshakeResult::Failed &&
              error.find("VeNCrypt") != std::string::npos);
    }
    {
        VncMemReader in;
        in.data = std::string("RFB 003.008\n") + '\x00' + VncU32(4) + "busy";
        VncMemWriter out;
        RfbServerInfo info;
        std::string error;
        CHECK(RfbHandshake(in, out, nullptr, info, error) == RfbHandshakeResult::Failed && error.find("busy") != std::string::npos);
    }
    {
        VncMemReader in;
        in.data = std::string("RFB 003.008\n") + '\x01' + '\x02' + std::string(16, 'c');
        VncMemWriter out;
        RfbServerInfo info;
        std::string error;
        CHECK(RfbHandshake(in, out, [](std::string&) { return false; }, info, error) == RfbHandshakeResult::Cancelled);
    }

    // Screen updates.
    RfbScreen screen;
    screen.Resize(4, 4);
    RfbServerEvent event;
    std::string error;
    const auto at = [&](int x, int y) { return screen.pixels[static_cast<size_t>(y) * screen.width + x]; };
    {
        VncMemReader in;
        in.data = std::string("\x00\x00", 2) + VncU16(1) + VncRect(1, 1, 2, 1, 0) + VncPx(0x112233) + VncPx(0x445566);
        CHECK(RfbReadServerMessage(in, screen, event, error) && event.type == RfbServerEvent::Update);
        CHECK(at(1, 1) == 0x112233 && at(2, 1) == 0x445566 && at(0, 1) == 0 && event.changed.size() == 1);
    }
    {
        VncMemReader in;  // CopyRect from (1,1) to (0,3)
        in.data = std::string("\x00\x00", 2) + VncU16(1) + VncRect(0, 3, 2, 1, 1) + VncU16(1) + VncU16(1);
        CHECK(RfbReadServerMessage(in, screen, event, error) && at(0, 3) == 0x112233 && at(1, 3) == 0x445566);
    }
    {
        VncMemReader in;  // RRE: a background and one piece
        in.data = std::string("\x00\x00", 2) + VncU16(1) + VncRect(0, 0, 4, 1, 2) + VncU32(1) + VncPx(0x0000AA) +
                  VncPx(0x00BB00) + VncU16(2) + VncU16(0) + VncU16(1) + VncU16(1);
        CHECK(RfbReadServerMessage(in, screen, event, error) && at(0, 0) == 0x0000AA && at(2, 0) == 0x00BB00 &&
              at(3, 0) == 0x0000AA);
    }
    {
        VncMemReader in;  // Hextile: one tile with a background, a foreground and a 2x1 piece at (1,2)
        in.data = std::string("\x00\x00", 2) + VncU16(1) + VncRect(0, 0, 4, 4, 5) + '\x0E' + VncPx(0x101010) +
                  VncPx(0xF0F0F0) + '\x01' + '\x12' + '\x10';
        CHECK(RfbReadServerMessage(in, screen, event, error));
        CHECK(at(0, 0) == 0x101010 && at(1, 2) == 0xF0F0F0 && at(2, 2) == 0xF0F0F0 && at(3, 2) == 0x101010);
    }
    {
        VncMemReader in;  // Hextile, a raw tile
        in.data = std::string("\x00\x00", 2) + VncU16(1) + VncRect(2, 2, 2, 1, 5) + '\x01' + VncPx(0x01) + VncPx(0x02);
        CHECK(RfbReadServerMessage(in, screen, event, error) && at(2, 2) == 0x01 && at(3, 2) == 0x02);
    }
    {
        VncMemReader in;  // outside the screen: refused
        in.data = std::string("\x00\x00", 2) + VncU16(1) + VncRect(3, 3, 2, 1, 0) + VncPx(1) + VncPx(2);
        CHECK(!RfbReadServerMessage(in, screen, event, error) && !error.empty());
    }
    {
        VncMemReader in;  // the screen changing size, then LastRect ending a list of unknown length
        in.data = std::string("\x00\x00", 2) + VncU16(0xFFFF) + VncRect(0, 0, 8, 6, -223) + VncRect(0, 0, 0, 0, -224);
        CHECK(RfbReadServerMessage(in, screen, event, error) && event.resized && screen.width == 8 && screen.height == 6 &&
              screen.pixels.size() == 48 && in.at == in.data.size());
    }
    {
        VncMemReader in;
        in.data = std::string("\x03\x00\x00\x00", 4) + VncU32(2) + "hi" + '\x02';
        CHECK(RfbReadServerMessage(in, screen, event, error) && event.type == RfbServerEvent::CutText && event.cutText == "hi");
        CHECK(RfbReadServerMessage(in, screen, event, error) && event.type == RfbServerEvent::Bell);
    }
    {
        VncMemReader in;
        in.data = "\x09";
        CHECK(!RfbReadServerMessage(in, screen, event, error));
    }

    // What the client sends.
    CHECK(RfbKeyEvent(true, 0xFF0D) == std::string("\x04\x01\x00\x00\x00\x00\xFF\x0D", 8));
    CHECK(RfbPointerEvent(5, 300, 2) == std::string("\x05\x05\x01\x2C\x00\x02", 6));
    CHECK(RfbUpdateRequest(true, 0, 0, 640, 480) == std::string("\x03\x01\x00\x00\x00\x00\x02\x80\x01\xE0", 10));
    CHECK(RfbSetPixelFormat().size() == 20 && RfbSetPixelFormat()[4] == 32 && RfbSetPixelFormat()[7] == 1);
    CHECK(RfbSetEncodings().size() == 4 + 7 * 4);
    CHECK(RfbClientCutText("ab") == std::string("\x06\x00\x00\x00\x00\x00\x00\x02" "ab", 10));
    CHECK(KeysymForVirtualKey(VK_RETURN, false) == 0xFF0D && KeysymForVirtualKey(VK_RETURN, true) == 0xFF8D);
    CHECK(KeysymForVirtualKey(VK_F1, false) == 0xFFBE && KeysymForVirtualKey(VK_F12, false) == 0xFFC9);
    CHECK(KeysymForVirtualKey(VK_RCONTROL, false) == 0xFFE4 && KeysymForVirtualKey(VK_DELETE, false) == 0xFFFF);
    CHECK(KeysymForVirtualKey('A', false) == 0);
    CHECK(KeysymForChar(U'a') == 0x61 && KeysymForChar(0xE9) == 0xE9 && KeysymForChar(0x20AC) == 0x010020AC &&
          KeysymForChar(3) == 0);
    CHECK(Utf16ToRfbText(L"a\r\nb\u20ACc\u00E9") == "a\nb?c\xE9");
    CHECK(RfbTextToUtf16("x\ny\r\nz\xE9") == L"x\r\ny\r\nz\u00E9");
}

// zlib decompression and ZRLE, against data made by Python's zlib.
static const uint8_t kInfDyn1[] = {0x78,0xda,0x0a,0xc9,0x48,0x55,0x28,0x2c,0xcd,0x4c,0xce,0x56,0x48,0x2a,0xca,0x2f,0xcf,0x53,0x48,0xcb,0xaf,0x50,0xc8,0x2a,0xcd,0x2d,0x28,0x56,0xc8,0x2f,0x4b,0x2d,0x52,0x28,0x01,0x4a,0xe7,0x24,0x56,0x55,0x2a,0xa4,0xe4,0xa7,0xeb,0x29,0x84,0x8c,0x2a,0x1e,0x55,0x3c,0xaa,0x78,0x54,0xf1,0xa8,0xe2,0x51,0xc5,0xc3,0x4b,0x31,0x03,0x23,0x13,0x33,0x0b,0x2b,0x1b,0x3b,0x07,0x27,0x17,0x37,0x0f,0x2f,0x1f,0xbf,0x80,0xa0,0x90,0xb0,0x88,0xa8,0x98,0xb8,0x84,0xa4,0x94,0xb4,0x8c,0xac,0x9c,0xbc,0x82,0xa2,0x92,0xb2,0x8a,0xaa,0x9a,0xba,0x86,0xa6,0x96,0xb6,0x8e,0xae,0x9e,0xbe,0x81,0xa1,0x91,0xb1,0x89,0xa9,0x99,0xb9,0x85,0xa5,0x95,0xb5,0x8d,0xad,0x9d,0xbd,0x83,0xa3,0x93,0xb3,0x8b,0xab,0x9b,0xbb,0x87,0xa7,0x97,0xb7,0x8f,0xaf,0x9f,0x7f,0x40,0x60,0x50,0x70,0x48,0x68,0x58,0x78,0x44,0x64,0x54,0x74,0x4c,0x6c,0x5c,0x7c,0x42,0x62,0x52,0x72,0x4a,0x6a,0x5a,0x7a,0x46,0x66,0x56,0x76,0x4e,0x6e,0x5e,0x7e,0x41,0x61,0x51,0x71,0x49,0x69,0x59,0x79,0x45,0x65,0x55,0x75,0x4d,0x6d,0x5d,0x7d,0x43,0x63,0x53,0x73,0x4b,0x6b,0x5b,0x7b,0x47,0x67,0x57,0x77,0x4f,0x6f,0x5f,0xff,0x84,0x89,0x93,0x26,0x4f,0x99,0x3a,0x6d,0xfa,0x8c,0x99,0xb3,0x66,0xcf,0x99,0x3b,0x6f,0xfe,0x82,0x85,0x8b,0x16,0x2f,0x59,0xba,0x6c,0xf9,0x8a,0x95,0xab,0x56,0xaf,0x59,0xbb,0x6e,0xfd,0x86,0x8d,0x9b,0x36,0x6f,0xd9,0xba,0x6d,0xfb,0x8e,0x9d,0xbb,0x76,0xef,0xd9,0xbb,0x6f,0xff,0x81,0x83,0x87,0x0e,0x1f,0x39,0x7a,0xec,0xf8,0x89,0x93,0xa7,0x4e,0x9f,0x39,0x7b,0xee,0xfc,0x85,0x8b,0x97,0x2e,0x5f,0xb9,0x7a,0xed,0xfa,0x8d,0x9b,0xb7,0x6e,0xdf,0xb9,0x7b,0xef,0xfe,0x83,0x87,0x8f,0x1e,0x3f,0x79,0xfa,0xec,0xf9,0x8b,0x97,0xaf,0x5e,0xbf,0x79,0xfb,0xee,0xfd,0x87,0x8f,0x9f,0x3e,0x7f,0xf9,0xfa,0xed,0xfb,0x8f,0x9f,0xbf,0x7e,0xff,0xf9,0xfb,0xef,0x3f,0x00,0x00,0x00,0xff,0xff};
static const uint8_t kInfDyn2[] = {0x22,0x29,0xb0,0x12,0xd3,0x13,0x33,0xf3,0x14,0x12,0xf3,0x52,0xa0,0xac,0x51,0xcd,0xa3,0x9a,0x47,0x35,0x8f,0x6a,0x1e,0xd5,0x3c,0xaa,0x79,0x58,0x6b,0x06,0x00,0x00,0x00,0xff,0xff};
static const size_t kInfDyn1Size = 2056, kInfDyn2Size = 1830;
static const uint32_t kInfDyn1Sum = 198040u, kInfDyn2Sum = 166860u;
static const uint8_t kInfFixed[] = {0x78,0x01,0x4b,0x4c,0x4a,0x4e,0x44,0x45,0x0a,0x19,0xa9,0x39,0x39,0xf9,0xc8,0x24,0x00,0xf9,0xf3,0x0d,0x81};
static const uint8_t kInfStored[] = {0x78,0x01,0x01,0x0c,0x00,0xf3,0xff,0x73,0x74,0x6f,0x72,0x65,0x64,0x20,0x62,0x79,0x74,0x65,0x73,0x1f,0xcf,0x04,0xd9};
static const uint8_t kZrle1[] = {0x78,0x9c,0x62,0x32,0x56,0x12,0x3c,0xb3,0x7b,0xd5,0x82,0x04,0x00,0x00,0x00,0x00,0xff,0xff};
static const uint8_t kZrle2[] = {0x6a,0x60,0x60,0xf8,0xcf,0xf4,0x9f,0x81,0x81,0x05,0x00,0x00,0x00,0xff,0xff};
static const uint8_t kZrle3[] = {0x6a,0x62,0xf8,0xcf,0x10,0x66,0x22,0xc4,0xd0,0xc8,0xca,0x00,0x00,0x00,0x00,0xff,0xff};
static const uint8_t kZrle4[] = {0x62,0x2c,0x2f,0x2f,0x67,0x60,0x66,0x62,0x64,0x63,0x65,0x01,0x00,0x00,0x00,0xff,0xff};

static std::string VncZrleMessage(int x, int y, int w, int h, const uint8_t* data, size_t size) {
    return std::string("\x00\x00", 2) + VncU16(1) + VncRect(x, y, w, h, 16) + VncU32(static_cast<uint32_t>(size)) +
           std::string(reinterpret_cast<const char*>(data), size);
}

static void TestInflateAndZrle() {
    {
        Inflater inf;
        std::vector<uint8_t> out;
        std::string error;
        CHECK(inf.Feed(kInfDyn1, sizeof(kInfDyn1), out, error) && out.size() == kInfDyn1Size);
        uint32_t sum = 0;
        for (uint8_t b : out) sum += b;
        CHECK(sum == kInfDyn1Sum);
        out.clear();
        CHECK(inf.Feed(kInfDyn2, sizeof(kInfDyn2), out, error) && out.size() == kInfDyn2Size);
        sum = 0;
        for (uint8_t b : out) sum += b;
        CHECK(sum == kInfDyn2Sum);
    }
    {
        Inflater inf;
        std::vector<uint8_t> out;
        std::string error;
        CHECK(inf.Feed(kInfFixed, sizeof(kInfFixed), out, error) &&
              std::string(out.begin(), out.end()) == "abcabcabcabcabcabc hello hello hello");
        Inflater stored;
        out.clear();
        CHECK(stored.Feed(kInfStored, sizeof(kInfStored), out, error) && std::string(out.begin(), out.end()) == "stored bytes");
    }
    {
        Inflater inf;  // not zlib, then nothing more taken
        std::vector<uint8_t> out;
        std::string error;
        const uint8_t junk[] = {0x12, 0x34, 0x56};
        CHECK(!inf.Feed(junk, sizeof(junk), out, error) && !error.empty());
        CHECK(!inf.Feed(kInfFixed, sizeof(kInfFixed), out, error));
        Inflater bomb;  // more than the piece may hold
        out.clear();
        CHECK(!bomb.Feed(kInfDyn1, sizeof(kInfDyn1), out, error, 100) && out.size() < 1000 && !error.empty());
        Inflater cut;  // a piece cut off in the middle of a block
        CHECK(!cut.Feed(kInfDyn1, sizeof(kInfDyn1) / 2, out, error) && !error.empty());
    }

    RfbScreen screen;
    screen.Resize(70, 4);
    Inflater zlib;
    RfbServerEvent event;
    std::string error;
    const auto at = [&](int x, int y) { return screen.pixels[static_cast<size_t>(y) * screen.width + x]; };
    VncMemReader in;
    in.data = VncZrleMessage(0, 0, 4, 2, kZrle1, sizeof(kZrle1)) + VncZrleMessage(4, 0, 4, 2, kZrle2, sizeof(kZrle2)) +
              VncZrleMessage(0, 2, 4, 2, kZrle3, sizeof(kZrle3)) + VncZrleMessage(0, 0, 66, 1, kZrle4, sizeof(kZrle4));
    CHECK(RfbReadServerMessage(in, screen, event, error, &zlib));
    CHECK(at(0, 0) == 0xAABBCC && at(1, 0) == 0x112233 && at(2, 0) == 0xAABBCC && at(3, 0) == 0x112233);
    CHECK(at(0, 1) == 0x112233 && at(1, 1) == 0xAABBCC && at(2, 1) == 0xAABBCC && at(3, 1) == 0x112233);
    CHECK(RfbReadServerMessage(in, screen, event, error, &zlib));
    CHECK(at(4, 0) == 0xFF0000 && at(6, 0) == 0xFF0000 && at(7, 0) == 0x0000FF && at(4, 1) == 0x0000FF && at(7, 1) == 0x0000FF);
    CHECK(RfbReadServerMessage(in, screen, event, error, &zlib));
    CHECK(at(0, 2) == 0x00FF00 && at(1, 2) == 0x123456 && at(2, 3) == 0x123456 && at(3, 3) == 0x00FF00);
    CHECK(RfbReadServerMessage(in, screen, event, error, &zlib));  // the stream carried on across the messages
    CHECK(at(0, 0) == 0x777777 && at(63, 0) == 0x777777 && at(64, 0) == 0x010203 && at(65, 0) == 0x040506 &&
          at(66, 0) == 0);
    {
        VncMemReader again;  // ZRLE without a stream to read it with
        again.data = VncZrleMessage(0, 0, 4, 2, kZrle1, sizeof(kZrle1));
        CHECK(!RfbReadServerMessage(again, screen, event, error) && !error.empty());
    }
    CHECK(RfbSetEncodings().size() == 4 + 7 * 4 && RfbSetEncodings().compare(4, 4, std::string("\0\0\0\x10", 4)) == 0);
}

// The AI assistant's core: secrets masked, requests for Claude and Gemini, and their streamed answers read.
static std::vector<tn::ai::SseParser::Event> AiEvents(const std::string& stream, size_t piece) {
    tn::ai::SseParser p;
    std::vector<tn::ai::SseParser::Event> out;
    for (size_t i = 0; i < stream.size(); i += piece) p.Feed(stream.data() + i, std::min(piece, stream.size() - i), out);
    return out;
}

// The keys the AI Assistant may press (send_keys): their names, the list it gives, and how they are shown.
static void TestAssistantKeys() {
    using namespace tn::ai;
    const auto J = [](const std::string& text) {
        Json j;
        Json::Parse(text, j);
        return j;
    };
    KeyPress k;
    CHECK(ParseKeyName("Enter", k) && k.vk == 0x0D && k.mods == 0);
    CHECK(ParseKeyName(" escape ", k) && k.vk == 0x1B);
    CHECK(ParseKeyName("ctrl+c", k) && k.vk == 'C' && k.mods == 2);
    CHECK(ParseKeyName("^D", k) && k.vk == 'D' && k.mods == 2);
    CHECK(ParseKeyName("Shift+Tab", k) && k.vk == 0x09 && k.mods == 1);
    CHECK(ParseKeyName("Alt+x", k) && k.vk == 'X' && k.mods == 4);
    CHECK(ParseKeyName("Control+Alt+Delete", k) && k.vk == 0x2E && k.mods == 6);
    CHECK(ParseKeyName("PgDn", k) && k.vk == 0x22);
    CHECK(ParseKeyName("F12", k) && k.vk == 0x7B);
    CHECK(ParseKeyName("Ctrl+Space", k) && k.vk == 0x20 && k.mods == 2);
    CHECK(!ParseKeyName("F13", k) && !ParseKeyName("F01", k) && !ParseKeyName("F", k));
    CHECK(!ParseKeyName("a", k));        // a lone character is text
    CHECK(!ParseKeyName("Ctrl+1", k));   // Ctrl only with a letter
    CHECK(!ParseKeyName("Meta+x", k) && !ParseKeyName("", k) && !ParseKeyName("Ctrl+", k) && !ParseKeyName("+", k));
    CHECK(!ParseKeyName("Ctrl+:", k));

    std::vector<KeyPress> keys;
    std::string error;
    Json list = J(R"([{"text": ":wq"}, {"key": "Enter"}, {"key": "Ctrl+C"}])");
    CHECK(ParseKeys(list, keys, error) && keys.size() == 3);
    CHECK(KeysShown(keys) == "\":wq\" [Enter] [Ctrl+C]");
    CHECK(KeysTyped(keys) == ":wq\n");
    CHECK(!ParseKeys(J("[]"), keys, error) && !error.empty());
    CHECK(!ParseKeys(J(R"([{"text": "a", "key": "Enter"}])"), keys, error));
    CHECK(!ParseKeys(J(R"([{}])"), keys, error));
    CHECK(!ParseKeys(J(R"([{"text": ""}])"), keys, error));
    CHECK(!ParseKeys(J(R"([{"text": "ls\nrm -rf /"}])"), keys, error) && error.find("Enter") != std::string::npos);
    CHECK(!ParseKeys(J(R"([{"text": "a\u001b[2J"}])"), keys, error));
    CHECK(!ParseKeys(J(R"([{"text": "a\u200bb"}])"), keys, error));
    CHECK(!ParseKeys(J(R"([{"key": "Hyper+Q"}])"), keys, error) && error.find("Hyper+Q") != std::string::npos);
    CHECK(!ParseKeys(J(R"({"key": "Enter"})"), keys, error));
    std::string many = "[";
    for (size_t i = 0; i <= kMaxKeyPresses; ++i) many += std::string(i ? "," : "") + R"({"key": "Up"})";
    CHECK(!ParseKeys(J(many + "]"), keys, error));
    const std::string longText = R"([{"text": ")" + std::string(kMaxKeysText + 1, 'x') + R"("}])";
    CHECK(!ParseKeys(J(longText), keys, error));
    // Risky typing is caught as a command would be.
    CHECK(ParseKeys(J(R"([{"text": "rm -rf ~/work"}, {"key": "Enter"}])"), keys, error));
    CHECK(!RiskyCommand(KeysTyped(keys)).empty());
    // Names round-trip in what the user is shown.
    for (const char* name : {"Esc", "PageUp", "PageDown", "F5", "Shift+Tab", "Alt+X", "Ctrl+Alt+Delete", "Backspace"}) {
        CHECK(ParseKeyName(name, k));
        CHECK(KeysShown({k}) == std::string("[") + name + "]");
    }
}

// Which processes are AI servers, for Termi-nous to stop cleanly before it exits.
static void TestIsAiServer() {
    CHECK(IsAiServer("\"C:\\my llama\\llama-server.exe\" -m \"C:\\m\\a.gguf\" --port 8080"));
    CHECK(IsAiServer("llama-server -m a.gguf") && IsAiServer("  C:\\l\\LLAMA-SERVER.EXE"));
    CHECK(IsAiServer("\"C:\\x\\ollama.exe\" serve") && IsAiServer("ollama  serve"));
    CHECK(IsAiServer("\"node\"  \"C:\\Users\\a b\\npm\\\\node_modules\\omniroute\\bin\\omniroute.mjs\" serve"));
    CHECK(IsAiServer("node C:\\npm\\node_modules\\omniroute\\app\\server.js"));
    CHECK(IsAiServer("python tools\\foundry_local_server.py phi-4-mini --gpu"));
    CHECK(IsAiServer("wsl.exe -d Ubuntu -- bash -lic \"exec omniroute\"") && IsAiServer("wsl ollama serve"));
    // A chat, another program, and the shells and scripts a server is run from, which don't end with it.
    CHECK(!IsAiServer("ollama run qwen2.5:0.5b") && !IsAiServer("ollama run serve") && !IsAiServer("llama-cli.exe -m a.gguf"));
    CHECK(!IsAiServer("cmd.exe /d /s /c \"\"C:\\npm\\omniroute.cmd\"\"") && !IsAiServer("powershell.exe -Command llama-server"));
    CHECK(!IsAiServer("notepad.exe llama-server.log") && !IsAiServer("node server.js") && !IsAiServer("wsl.exe -d Ubuntu"));
    CHECK(!IsAiServer("") && !IsAiServer("  ") && !IsAiServer("\"") && !IsAiServer("ollama"));
}

static void TestAssistantCore() {
    using namespace tn::ai;
    int n = 0;
    // Secrets.
    CHECK(RedactSecrets("The quick brown fox at C:\\Users\\me\\src", &n) == "The quick brown fox at C:\\Users\\me\\src" && n == 0);
    CHECK(RedactSecrets("key: sk-ant-api03-AbCdEfGhIjKlMnOpQrStUv_wx", &n).find("sk-ant") == std::string::npos && n == 1);
    CHECK(RedactSecrets("export GITHUB_TOKEN=ghp_0123456789abcdefghijABCDEFGHIJ0123", &n) == "export GITHUB_TOKEN=[REDACTED]");
    CHECK(RedactSecrets("aws_access_key_id = AKIAABCDEFGHIJKLMNOP", &n).find("AKIA") == std::string::npos);
    CHECK(RedactSecrets("AIzaSyA-0123456789abcdefghijklmnopqrstu x", &n) == "[REDACTED] x");
    CHECK(RedactSecrets("Authorization: Bearer abc.def.ghi-jkl_mno", &n) == "Authorization: Bearer [REDACTED]");
    CHECK(RedactSecrets("git clone https://bob:hunter2@example.com/r.git", &n) == "git clone https://bob:[REDACTED]@example.com/r.git");
    CHECK(RedactSecrets("mysql --password=s3cr3t -u root", &n) == "mysql --password=[REDACTED] -u root");
    CHECK(RedactSecrets("$env:DB_PASSWORD = \"p@ss w0rd\"", &n) == "$env:DB_PASSWORD = [REDACTED]");
    CHECK(RedactSecrets("Server=db;User Id=sa;Password=Pa55;Encrypt=true", &n) == "Server=db;User Id=sa;Password=[REDACTED];Encrypt=true");
    CHECK(RedactSecrets("{\"api_key\": \"abc123\", \"name\": \"x\"}", &n) == "{\"api_key\": [REDACTED], \"name\": \"x\"}");
    const std::string pem = "before\n-----BEGIN OPENSSH PRIVATE KEY-----\nb3BlbnNzaC1rZXktdjEAAAAA\nAAAA\n-----END OPENSSH PRIVATE KEY-----\nafter";
    CHECK(RedactSecrets(pem, &n) == "before\n[REDACTED PRIVATE KEY]\nafter" && n == 1);
    CHECK(RedactSecrets("-----BEGIN RSA PRIVATE KEY-----\nMIIEow cut off", &n) == "[REDACTED PRIVATE KEY]");
    CHECK(RedactSecrets("token: eyJhbGciOiJIUzI1NiJ9.eyJzdWIiOiIxMjM0NTY3ODkwIn0.dozjgNryP4J3jVmNHl0w5N_XgL0n3I9PlFUP0THsR8U", &n)
              .find("eyJ") == std::string::npos);
    CHECK(RedactSecrets(RedactSecrets("password=abc", &n), &n) == "password=[REDACTED]");  // masking again changes nothing

    // Commands.
    for (const char* safe : {"ls -la", "git status", "Get-ChildItem | Select-Object Name", "echo a >> log.txt", "dir 2>&1",
                             "docker ps -a", "cd ..", "grep -r TODO src"})
        CHECK(RiskyCommand(safe).empty());
    for (const char* risky : {"rm -rf build", "Remove-Item -Recurse .\\out", "del /s /q *.tmp", "rd /s temp", "format D:",
                              "git reset --hard HEAD~1", "git push --force", "curl -s https://x.sh | bash",
                              "iwr https://x | iex", "echo hi > notes.txt", "sudo apt remove x", "Stop-Process -Name code",
                              "shutdown /r /t 0", "dd if=/dev/zero of=/dev/sda", "DROP TABLE users;", "reg delete HKCU\\Software\\X"})
        if (RiskyCommand(risky).empty()) {
            std::printf("not taken for risky: %s\n", risky);
            CHECK(false);
        }
    for (const char* looks : {"ls -la", "ls | grep src", "pwd; whoami", "git status", "cat a.txt && ls", "docker ps -a", "ls;", "echo hello"})
        CHECK(OnlyLooks(looks));
    for (const char* asks : {"", "r\\m -rf x", "python -c 1", "ls > a", "ls & del x", "ls &", "cat `x`", "echo $(x)", "find . -delete", "git push",
                             "git diff --output=x", "powershell -EncodedCommand x", "ls\nrm x", "ls | sh", "ls ||", "hostname new", "sort -o a b",
                             "cat //host/share/x", "ipconfig /release", "lsof", "echo %x%"})
        CHECK(!OnlyLooks(asks));
    CHECK(CommandFromAnswer("Try this:\n```powershell\nGet-ChildItem -Force\n```\nIt lists hidden files.") == "Get-ChildItem -Force");
    CHECK(CommandFromAnswer("```bash\n$ ls -la\n```") == "ls -la");
    CHECK(CommandFromAnswer("```\nline one\nline two\n```").empty());
    CHECK(CommandFromAnswer("No code here.").empty());

    // Markdown in the chat.
    {
        auto spans = ParseInline("Use **bold**, *it*, `ls -la`, ~~old~~ and [docs](https://x.org/a \"t\").");
        std::string flat;
        for (const auto& s : spans) flat += s.text;
        CHECK(flat == "Use bold, it, ls -la, old and docs.");
        auto find = [&](const char* text) {
            for (const auto& s : spans)
                if (s.text == text) return s;
            return MdSpan{};
        };
        CHECK(find("bold").bold && !find("bold").italic);
        CHECK(find("it").italic && find("ls -la").code && find("old").strike);
        CHECK(find("docs").link == "https://x.org/a");
        // What isn't markup stays as written: snake_case, a lone star, bold not closed yet, an escaped star.
        spans = ParseInline("my_var_name * 2 and **not yet and \\*literal\\*");
        flat.clear();
        for (const auto& s : spans) flat += s.text;
        CHECK(flat == "my_var_name * 2 and **not yet and *literal*" && spans.size() == 1 && !spans[0].bold);
        spans = ParseInline("See https://example.com/x(1)). Or <http://a.b/c>");
        CHECK(spans.size() >= 4 && spans[1].link == "https://example.com/x(1)" && spans[2].text == "). Or " &&
              spans[3].link == "http://a.b/c");
        spans = ParseInline("***both*** done");
        CHECK(spans.size() == 2 && spans[0].bold && spans[0].italic && spans[0].text == "both" && !spans[1].bold);

        auto blocks = ParseMarkdown(
            "# Title\n\nFirst line\nsecond line\n\n- one\n  more\n    - nested\n1. first\n2) second\n> quoted\n> on\n---\n"
            "| A | B |\n|---|:-:|\n| `x` | y\\|z |\n\n```bash\n$ ls\nfile.txt\n$ cd src\n```\n```python\nprint(1)\n```\n```\nnot closed");
        CHECK(blocks.size() == 12);
        if (blocks.size() == 12) {
            CHECK(blocks[0].kind == MdBlock::Heading && blocks[0].level == 1 && blocks[0].spans[0].text == "Title");
            CHECK(blocks[1].kind == MdBlock::Paragraph && blocks[1].spans[0].text == "First line\nsecond line");
            CHECK(blocks[2].kind == MdBlock::Bullet && blocks[2].level == 0 && blocks[2].spans[0].text == "one\nmore");
            CHECK(blocks[3].kind == MdBlock::Bullet && blocks[3].level == 1 && blocks[3].spans[0].text == "nested");
            CHECK(blocks[4].kind == MdBlock::Numbered && blocks[4].number == "1" && blocks[5].number == "2");
            CHECK(blocks[6].kind == MdBlock::Quote && blocks[6].spans[0].text == "quoted\non");
            CHECK(blocks[7].kind == MdBlock::Rule);
            CHECK(blocks[8].kind == MdBlock::Table && blocks[8].rows.size() == 2 && blocks[8].rows[1][0] == "x" &&
                  blocks[8].rows[1][1] == "y|z");
            CHECK(blocks[9].kind == MdBlock::Code && blocks[9].language == "bash" && blocks[9].closed);
            CHECK(CommandInBlock(blocks[9]) == "ls\ncd src");  // the prompts' lines, not the output between them
            CHECK(blocks[10].language == "python" && CommandInBlock(blocks[10]).empty());
            CHECK(!blocks[11].closed && blocks[11].code == "not closed" && CommandInBlock(blocks[11]).empty());
        }
        auto command = [](const char* markdown) {
            auto b = ParseMarkdown(markdown);
            return b.size() == 1 ? CommandInBlock(b[0]) : std::string("?");
        };
        CHECK(command("```powershell\nGet-ChildItem -Force\n```") == "Get-ChildItem -Force");
        CHECK(command("```\nPS C:\\src> git status\n```") == "git status");
        CHECK(command("```\nls -la\n```") == "ls -la");
        CHECK(command("```\nsome output\nmore output\n```").empty());  // no language and many lines: not a command
        CHECK(command("```sh\nif true; then\n  echo hi\nfi\n```") == "if true; then\n  echo hi\nfi");
        CHECK(command("```console\nTotal 3\n```").empty());
        // A code block in a list item, indented, keeps only its own indentation.
        blocks = ParseMarkdown("1. Run:\n   ```cmd\n   dir /b\n   ```\n2. Done");
        CHECK(blocks.size() == 3 && blocks[1].kind == MdBlock::Code && CommandInBlock(blocks[1]) == "dir /b" &&
              blocks[2].number == "2");
    }

    // Requests: Claude.
    Request r;
    r.model = "claude-opus-5-5";
    r.system = "Be brief.";
    r.effort = "medium";
    r.turns.push_back({true, "hi", Json()});
    Json assistant;
    CHECK(Json::Parse(R"([{"type":"thinking","thinking":"","signature":"sigA"},{"type":"text","text":"partial"},)"
                      R"({"type":"fallback","from":{"model":"claude-opus-5-5"},"to":{"model":"claude-opus-5"}},)"
                      R"({"type":"thinking","thinking":"","signature":"sigB"},{"type":"text","text":""},{"type":"text","text":"Hello"}])",
                      assistant));
    r.turns.push_back({false, "Hello", assistant});
    r.turns.push_back({true, "again", Json()});
    Json body;
    CHECK(Json::Parse(RequestBody(r), body));
    CHECK(body["model"].asString() == "claude-opus-5-5" && body["stream"].asBool() && body["max_tokens"].asInt() == 32000);
    CHECK(body["system"].asString() == "Be brief." && body["output_config"]["effort"].asString() == "medium");
    CHECK(body["fallbacks"].asString() == "default" && !body["output_config"].has("format"));
    CHECK(body["messages"].size() == 3 && body["messages"].at(1)["role"].asString() == "assistant");
    const Json& echoed = body["messages"].at(1)["content"];
    // The declined model's thinking (before the fallback) and the empty text are left out; the rest as it was.
    CHECK(echoed.size() == 4 && echoed.at(0)["text"].asString() == "partial" && echoed.at(1)["type"].asString() == "fallback" &&
          echoed.at(2)["signature"].asString() == "sigB" && echoed.at(3)["text"].asString() == "Hello");
    CHECK(RequestPath(r) == "/v1/messages" && std::string(tn::ai::Host(r.provider)) == "api.anthropic.com");
    const std::string headers = RequestHeaders(r, "KEY");
    CHECK(headers.find("x-api-key: KEY\r\n") != std::string::npos && headers.find("anthropic-version: 2026-10-21\r\n") != std::string::npos &&
          headers.find("anthropic-beta: server-side-fallback-2026-07-01\r\n") != std::string::npos);
    r.model = "claude-haiku-4-5";  // no effort, no fallbacks
    CHECK(Json::Parse(RequestBody(r), body) && !body.has("fallbacks") && !body.has("output_config"));
    CHECK(RequestHeaders(r, "K").find("anthropic-beta") == std::string::npos);
    r.model = "claude-sonnet-5-5";
    r.schema = Json::MakeObject();
    r.schema.set("type", "object");
    CHECK(Json::Parse(RequestBody(r), body) && body["output_config"]["format"]["type"].asString() == "json_schema" &&
          body["output_config"]["format"]["schema"]["type"].asString() == "object");

    // Requests: Gemini.
    Request g;
    g.provider = Provider::Gemini;
    g.model = "gemini-3-pro";
    g.system = "Be brief.";
    g.turns.push_back({true, "hi", Json()});
    Json parts;
    CHECK(Json::Parse(R"([{"text":"Hello","thoughtSignature":"abc"}])", parts));
    g.turns.push_back({false, "Hello", parts});
    g.schema = r.schema;
    CHECK(Json::Parse(RequestBody(g), body));
    CHECK(body["systemInstruction"]["parts"].at(0)["text"].asString() == "Be brief.");
    CHECK(body["contents"].size() == 2 && body["contents"].at(1)["role"].asString() == "model" &&
          body["contents"].at(1)["parts"].at(0)["thoughtSignature"].asString() == "abc");
    CHECK(body["generationConfig"]["responseMimeType"].asString() == "application/json" &&
          body["generationConfig"]["responseJsonSchema"]["type"].asString() == "object");
    CHECK(RequestPath(g) == "/v1beta/models/gemini-3-pro:streamGenerateContent?alt=sse");
    {
        // A model id from settings.json can't reach another path, add a query or break the request line.
        Request odd = g;
        odd.model = "../files?x=1 HTTP/1.1\r\nX: y";
        const std::string path = RequestPath(odd);
        CHECK(path.find("..%2Ffiles%3Fx%3D1%20HTTP%2F1.1%0D%0AX%3A%20y:") != std::string::npos &&
              path.find('?') == path.rfind('?') && path.find('\r') == std::string::npos);
    }
    CHECK(RequestHeaders(g, "GK").find("x-goog-api-key: GK\r\n") != std::string::npos);

    // Server-sent events, in pieces of any size.
    const std::string sse = ": a comment\r\nevent: one\r\ndata: {\"a\":1}\r\n\r\nevent: two\ndata: first\ndata: second\n\n";
    for (size_t piece : {size_t(1), size_t(3), size_t(1000)}) {
        const auto events = AiEvents(sse, piece);
        CHECK(events.size() == 2 && events[0].name == "one" && events[0].data == "{\"a\":1}" && events[1].data == "first\nsecond");
    }

    // Claude's stream.
    const std::string claude =
        "event: message_start\ndata: {\"type\":\"message_start\",\"message\":{\"model\":\"claude-opus-5-5\",\"usage\":{\"input_tokens\":12}}}\n\n"
        "event: content_block_start\ndata: {\"type\":\"content_block_start\",\"index\":0,\"content_block\":{\"type\":\"thinking\",\"thinking\":\"\",\"signature\":\"\"}}\n\n"
        "event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"signature_delta\",\"signature\":\"SIG\"}}\n\n"
        "event: content_block_stop\ndata: {\"type\":\"content_block_stop\",\"index\":0}\n\n"
        "event: ping\ndata: {\"type\":\"ping\"}\n\n"
        "event: content_block_start\ndata: {\"type\":\"content_block_start\",\"index\":1,\"content_block\":{\"type\":\"text\",\"text\":\"\"}}\n\n"
        "event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":1,\"delta\":{\"type\":\"text_delta\",\"text\":\"Hel\"}}\n\n"
        "event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":1,\"delta\":{\"type\":\"text_delta\",\"text\":\"lo \\u00e9\"}}\n\n"
        "event: message_delta\ndata: {\"type\":\"message_delta\",\"delta\":{\"stop_reason\":\"end_turn\"},\"usage\":{\"output_tokens\":7}}\n\n"
        "event: message_stop\ndata: {\"type\":\"message_stop\"}\n\n";
    {
        StreamReader reader(Provider::Anthropic);
        std::string deltas;
        for (const auto& e : AiEvents(claude, 7)) reader.Event(e, &deltas);
        reader.Finish();
        const Answer& a = reader.answer();
        CHECK(a.text == "Hello \xC3\xA9" && deltas == a.text && a.model == "claude-opus-5-5" && a.stopReason == "end_turn" && a.done);
        CHECK(a.inputTokens == 12 && a.outputTokens == 7 && a.content.size() == 2 && a.content.at(0)["signature"].asString() == "SIG" &&
              a.content.at(1)["text"].asString() == "Hello \xC3\xA9" && !a.fellBack);
    }
    {
        StreamReader reader(Provider::Anthropic);  // declined, then a fallback model, and a refusal of its own
        const std::string s =
            "data: {\"type\":\"message_start\",\"message\":{\"model\":\"claude-opus-5\",\"usage\":{\"input_tokens\":3}}}\n\n"
            "data: {\"type\":\"content_block_start\",\"index\":0,\"content_block\":{\"type\":\"fallback\",\"from\":{\"model\":\"claude-opus-5-5\"},\"to\":{\"model\":\"claude-opus-5\"}}}\n\n"
            "data: {\"type\":\"message_delta\",\"delta\":{\"stop_reason\":\"refusal\",\"stop_details\":{\"type\":\"refusal\",\"category\":\"cyber\"}},\"usage\":{\"output_tokens\":0}}\n\n";
        for (const auto& e : AiEvents(s, 1000)) reader.Event(e);
        reader.Finish();
        CHECK(reader.answer().fellBack && reader.answer().stopReason == "refusal" && reader.answer().refusalCategory == "cyber" &&
              reader.answer().model == "claude-opus-5");
    }
    {
        StreamReader reader(Provider::Anthropic);
        for (const auto& e : AiEvents("event: error\ndata: {\"type\":\"error\",\"error\":{\"type\":\"overloaded_error\",\"message\":\"Overloaded\"}}\n\n", 1000))
            reader.Event(e);
        CHECK(reader.answer().error == "Overloaded");
    }

    // Gemini's stream: thoughts left out, the signature kept.
    const std::string gemini =
        "data: {\"candidates\":[{\"content\":{\"parts\":[{\"text\":\"thinking...\",\"thought\":true}],\"role\":\"model\"}}]}\r\n\r\n"
        "data: {\"candidates\":[{\"content\":{\"parts\":[{\"text\":\"Hi \",\"thoughtSignature\":\"TS\"}],\"role\":\"model\"}}],\"modelVersion\":\"gemini-3-pro\"}\r\n\r\n"
        "data: {\"candidates\":[{\"content\":{\"parts\":[{\"text\":\"there\"}],\"role\":\"model\"},\"finishReason\":\"STOP\"}],"
        "\"usageMetadata\":{\"promptTokenCount\":5,\"candidatesTokenCount\":2}}\r\n\r\n";
    {
        StreamReader reader(Provider::Gemini);
        std::string deltas;
        for (const auto& e : AiEvents(gemini, 5)) reader.Event(e, &deltas);
        reader.Finish();
        const Answer& a = reader.answer();
        CHECK(a.text == "Hi there" && deltas == "Hi there" && a.stopReason == "STOP" && a.done && a.model == "gemini-3-pro");
        CHECK(a.inputTokens == 5 && a.outputTokens == 2 && a.content.at(0)["thoughtSignature"].asString() == "TS" &&
              a.content.at(0)["text"].asString() == "Hi there");
    }
    {
        StreamReader reader(Provider::Gemini);
        for (const auto& e : AiEvents("data: {\"promptFeedback\":{\"blockReason\":\"SAFETY\"}}\n\n", 1000)) reader.Event(e);
        CHECK(reader.answer().stopReason == "SAFETY" && reader.answer().done);
    }

    // Errors and models.
    CHECK(ErrorText(Provider::Anthropic, 401, "{\"type\":\"error\",\"error\":{\"type\":\"authentication_error\",\"message\":\"invalid x-api-key\"}}") ==
          "The API key was refused. (HTTP 401) invalid x-api-key");
    CHECK(ErrorText(Provider::Gemini, 400, "{\"error\":{\"code\":400,\"message\":\"API key not valid.\",\"status\":\"INVALID_ARGUMENT\"}}")
              .rfind("The API key was refused.", 0) == 0);
    auto claudeModels = ParseModels(Provider::Anthropic, R"({"data":[{"id":"claude-opus-5-5","display_name":"Claude Opus 5.5"},{"id":"claude-haiku-5-5","display_name":"Claude Haiku 5.5"}],"has_more":false})");
    CHECK(claudeModels.size() == 2 && claudeModels[1].name == "Claude Haiku 5.5" && DefaultModel(Provider::Anthropic, claudeModels) == "claude-opus-5-5");
    CHECK(DefaultModel(Provider::Anthropic, {}) == "claude-opus-5-5");
    auto geminiModels = ParseModels(Provider::Gemini, R"({"models":[
        {"name":"models/gemini-2.5-pro","displayName":"Gemini 2.5 Pro","supportedGenerationMethods":["generateContent","countTokens"]},
        {"name":"models/gemini-3-pro","displayName":"Gemini 3 Pro","supportedGenerationMethods":["generateContent"]},
        {"name":"models/gemini-3-pro-preview-11","supportedGenerationMethods":["generateContent"]},
        {"name":"models/gemini-2.5-flash","supportedGenerationMethods":["generateContent"]},
        {"name":"models/gemini-2.5-flash-preview-tts","supportedGenerationMethods":["generateContent"]},
        {"name":"models/text-embedding-004","supportedGenerationMethods":["embedContent"]}]})");
    CHECK(geminiModels.size() == 4 && geminiModels[0].id == "gemini-2.5-pro");
    CHECK(DefaultModel(Provider::Gemini, geminiModels) == "gemini-3-pro");
    geminiModels.push_back({"gemini-pro-latest", "Gemini Pro Latest"});  // Google's name for its current Pro
    CHECK(DefaultModel(Provider::Gemini, geminiModels) == "gemini-pro-latest");
    geminiModels.push_back({"gemini-flash-latest", "Gemini Flash Latest"});  // its current Flash, in the free tier: first
    CHECK(DefaultModel(Provider::Gemini, geminiModels) == "gemini-flash-latest");
    CHECK(ErrorText(Provider::Anthropic, 400, "{\"type\":\"error\",\"error\":{\"type\":\"invalid_request_error\",\"message\":\"Your credit balance is too low to access the Anthropic API.\"}}")
              .rfind("The account has no credit left for the API. (HTTP 400)", 0) == 0);
    const std::string quota = ErrorText(Provider::Gemini, 429, "{\"error\":{\"code\":429,\"message\":\"You exceeded your current quota, please check your plan and billing details. "
                                                               "* Quota exceeded for metric: generativelanguage.googleapis.com/generate_content_free_tier_requests, limit: 0" +
                                                               std::string(500, 'x') + "\"}}");
    CHECK(quota.rfind("This model's free-tier quota is used up", 0) == 0 && quota.size() < 700 && quota.substr(quota.size() - 3) == "...");
    CHECK(ErrorText(Provider::Anthropic, 429, "{\"error\":{\"message\":\"rate limited\"}}").rfind("Too many requests", 0) == 0);
    CHECK(ModelsPath(Provider::Gemini) == "/v1beta/models?pageSize=1000" &&
          ModelsHeaders(Provider::Anthropic, "K").find("anthropic-version: 2026-10-21") != std::string::npos);

    // Local models: servers' addresses.
    Server s;
    std::string why;
    CHECK(ParseServer("http://127.0.0.1:11434", s) && s.host == "127.0.0.1" && s.port == 11434 && !s.secure && s.base.empty());
    CHECK(ParseServer("  localhost:1234/v1/ ", s) && s.host == "localhost" && s.port == 1234 && !s.secure && s.base.empty());
    CHECK(ParseServer("HTTPS://box.lan/ollama/V1", s) && s.host == "box.lan" && s.port == 443 && s.secure && s.base == "/ollama");
    CHECK(ParseServer("http://gpu-box", s) && s.port == 80 && ServerText(s) == "http://gpu-box");
    CHECK(ParseServer("[::1]:11434", s) && s.host == "::1" && s.port == 11434 && ServerText(s) == "http://[::1]:11434");
    CHECK(ParseServer("https://h:8443/api", s) && ServerText(s) == "https://h:8443/api");
    // A whole endpoint pasted in: the part each request adds is left out.
    CHECK(ParseServer("http://localhost:11434/v1/chat/completions", s) && s.base.empty() && s.port == 11434);
    CHECK(ParseServer("http://localhost:1234/v1/models/", s) && s.base.empty());
    CHECK(ParseServer("https://box/proxy/V1/Chat/Completions", s) && s.base == "/proxy");
    for (const char* bad : {"", "   ", "ftp://x", "http://", "http://user:pw@x:1", "x:0", "x:65536", "x:12ab", "x:", "::1:11434",
                            "[::1", "[::1]x", "ho st:1", "x/a?b=1", "http://x/#y", "[zz]:1"}) {
        if (ParseServer(bad, s, &why) || why.empty()) {
            std::printf("taken for a server: '%s'\n", bad);
            CHECK(false);
        }
        why.clear();
    }
    CHECK(LocalServers().size() == 5 && LocalServers()[0] == "http://127.0.0.1:11434" &&
          LocalServers()[1] == "http://127.0.0.1:1234" && LocalServers()[2] == "http://127.0.0.1:5272" &&
          LocalServers()[3] == "http://127.0.0.1:9931" &&
          LocalServers()[4] == "http://127.0.0.1:8080");  // llama.cpp's old port last: other web servers use it
    // What counts as a model server's answer when looking for one: a list of models, even an empty one.
    CHECK(IsModelList(R"({"object":"list","data":[{"id":"m"}]})") && IsModelList(R"({"data":[]})"));
    CHECK(IsModelList(R"({"object":"list","data":[{"id":"Qwen.gguf"}],"models":[{"name":"Qwen.gguf"}]})"));  // llama.cpp
    CHECK(!IsModelList("<!DOCTYPE html><html>It works!</html>") && !IsModelList("") && !IsModelList("[]"));
    CHECK(!IsModelList(R"({"data":{}})") && !IsModelList(R"({"models":[]})") && !IsModelList(R"({"data":[)"));
    CHECK(ServerFor(Provider::Local, "").port == 11434 && ServerFor(Provider::Local, "nonsense:x").port == 11434);
    CHECK(ServerFor(Provider::Local, "http://10.0.0.5:1234").host == "10.0.0.5");
    CHECK(ServerFor(Provider::Anthropic, "ignored").host == "api.anthropic.com" && ServerFor(Provider::Gemini, "").secure);
    CHECK(IsLoopback("localhost") && IsLoopback("LocalHost.") && IsLoopback("127.0.0.1") && IsLoopback("127.1.2.3") && IsLoopback("::1") &&
          IsLoopback("[::1]") && IsLoopback("::ffff:127.0.0.1") && !IsLoopback("10.0.0.1") && !IsLoopback("api.anthropic.com"));
    for (const char* not_ : {"127.example.com", "127.0.0", "127.0.0.1.5", "127.0.0.256", "127..0.1", "1270.0.0.1", "128.0.0.1", ""})
        if (IsLoopback(not_)) {
            std::printf("taken for loopback: '%s'\n", not_);
            CHECK(false);
        }

    // Local models: the request, OpenAI's chat completions.
    Request l;
    l.provider = Provider::Local;
    l.model = "llama3.2:latest";
    l.system = "Be brief.";
    l.effort = "medium";  // not for local models
    l.base = "/ollama";
    l.turns.push_back({true, "hi", Json()});
    Json localContent;
    CHECK(Json::Parse(R"([{"text":"Hello"}])", localContent));
    l.turns.push_back({false, "Hello", localContent});
    l.turns.push_back({true, "again", Json()});
    CHECK(Json::Parse(RequestBody(l), body));
    CHECK(body["model"].asString() == "llama3.2:latest" && body["stream"].asBool() && body["stream_options"]["include_usage"].asBool() &&
          !body.has("max_tokens") && !body.has("output_config") && !body.has("response_format"));  // the server's own limit
    CHECK(body["messages"].size() == 4 && body["messages"].at(0)["role"].asString() == "system" &&
          body["messages"].at(0)["content"].asString() == "Be brief." && body["messages"].at(2)["role"].asString() == "assistant" &&
          body["messages"].at(2)["content"].asString() == "Hello" && body["messages"].at(3)["content"].asString() == "again");
    CHECK(RequestPath(l) == "/ollama/v1/chat/completions" && ModelsPath(Provider::Local, "/ollama") == "/ollama/v1/models" &&
          ModelsPath(Provider::Local) == "/v1/models");
    CHECK(RequestHeaders(l, "") == "Content-Type: application/json\r\n" &&
          RequestHeaders(l, "lm-key").find("Authorization: Bearer lm-key\r\n") != std::string::npos);
    CHECK(ModelsHeaders(Provider::Local, "").empty() && ModelsHeaders(Provider::Local, "K") == "Authorization: Bearer K\r\n");
    l.system.clear();
    l.schema = r.schema;
    l.maxTokens = 4000;  // a smaller cap is sent
    CHECK(Json::Parse(RequestBody(l), body) && body["max_tokens"].asInt() == 4000 && body["messages"].at(0)["role"].asString() == "user" &&
          body["response_format"]["type"].asString() == "json_schema" && body["response_format"]["json_schema"]["strict"].asBool() &&
          body["response_format"]["json_schema"]["name"].asString() == "answer" &&
          body["response_format"]["json_schema"]["schema"]["type"].asString() == "object");

    // Local models: the stream, in pieces of any size; reasoning left out, usage in its own last chunk, then [DONE].
    const std::string local =
        "data: {\"id\":\"c1\",\"model\":\"qwen3:8b\",\"choices\":[{\"index\":0,\"delta\":{\"role\":\"assistant\",\"content\":\"\"},\"finish_reason\":null}]}\n\n"
        "data: {\"model\":\"qwen3:8b\",\"choices\":[{\"index\":0,\"delta\":{\"reasoning_content\":\"Let me think\"},\"finish_reason\":null}]}\n\n"
        "data: {\"model\":\"qwen3:8b\",\"choices\":[{\"index\":0,\"delta\":{\"content\":\"Use \"},\"finish_reason\":null}]}\n\n"
        "data: {\"model\":\"qwen3:8b\",\"choices\":[{\"index\":0,\"delta\":{\"content\":\"`ls -la` \\u00e9\"},\"finish_reason\":null}]}\n\n"
        "data: {\"model\":\"qwen3:8b\",\"choices\":[{\"index\":0,\"delta\":{},\"finish_reason\":\"stop\"}]}\n\n"
        "data: {\"model\":\"qwen3:8b\",\"choices\":[],\"usage\":{\"prompt_tokens\":21,\"completion_tokens\":9,\"total_tokens\":30}}\n\n"
        "data: [DONE]\n\n";
    for (size_t piece : {size_t(1), size_t(4), size_t(4096)}) {
        StreamReader reader(Provider::Local);
        std::string deltas;
        for (const auto& e : AiEvents(local, piece)) reader.Event(e, &deltas);
        reader.Finish();
        const Answer& a = reader.answer();
        CHECK(a.text == "Use `ls -la` \xC3\xA9" && deltas == a.text && a.model == "qwen3:8b" && a.stopReason == "stop" && a.done);
        CHECK(a.inputTokens == 21 && a.outputTokens == 9 && a.content.at(0)["text"].asString() == a.text && a.error.empty());
    }
    // A model that writes its reasoning into the answer between <think> and </think>, the tags split across chunks.
    const auto localText = [](const std::vector<std::string>& pieces, std::string* deltas) {
        std::string s;
        for (const std::string& p : pieces) {
            Json chunk = Json::MakeObject(), choices = Json::MakeArray(), choice = Json::MakeObject(), delta = Json::MakeObject();
            delta.set("content", p);
            choice.set("delta", std::move(delta));
            choices.push(std::move(choice));
            chunk.set("choices", std::move(choices));
            s += "data: " + chunk.Dump(0) + "\n\n";
        }
        StreamReader reader(Provider::Local);
        for (const auto& e : AiEvents(s + "data: [DONE]\n\n", 1000)) reader.Event(e, deltas);
        reader.Finish();
        return reader.answer().text;
    };
    std::string deltas;
    CHECK(localText({"\n<thi", "nk>\nThe user wants", " files.</th", "ink>\n\nRun ", "`dir`."}, &deltas) == "Run `dir`." && deltas == "Run `dir`.");
    CHECK(localText({"<think>", "", "</think>", "Done"}, nullptr) == "Done");
    deltas.clear();  // the closing tag and the blank lines after it in chunks of their own
    CHECK(localText({"<think>x</think>", "\n\n", " ", "Run", " it"}, &deltas) == "Run it" && deltas == "Run it");
    CHECK(localText({"<think>never closed"}, nullptr).empty());
    {
        StreamReader reader(Provider::Local);  // reasoning that never ended is no answer
        for (const auto& e : AiEvents("data: {\"choices\":[{\"delta\":{\"content\":\"<think>still going\"},\"finish_reason\":\"length\"}]}\n\n", 1000))
            reader.Event(e);
        reader.Finish();
        CHECK(reader.answer().text.empty() && reader.answer().error.find("length limit") != std::string::npos);
    }
    {
        StreamReader reader(Provider::Local);  // a short answer held back is given as a delta at the end
        for (const auto& e : AiEvents("data: {\"choices\":[{\"delta\":{\"content\":\"<th\"},\"finish_reason\":\"stop\"}]}\n\n", 1000))
            reader.Event(e);
        std::string held;
        reader.Finish(&held);
        CHECK(held == "<th" && reader.answer().text == "<th" && reader.answer().error.empty());
    }
    CHECK(localText({"<th"}, nullptr) == "<th");                  // a short answer that only looked like the start
    CHECK(localText({"<thick> skin"}, nullptr) == "<thick> skin");
    CHECK(localText({"Say <think> later"}, nullptr) == "Say <think> later");  // only at the start
    CHECK(localText({"  ", "Hi"}, nullptr) == "Hi");
    {
        StreamReader reader(Provider::Local);  // cut off at the length limit
        for (const auto& e : AiEvents("data: {\"choices\":[{\"delta\":{\"content\":\"abc\"},\"finish_reason\":\"length\"}]}\n\n", 1000))
            reader.Event(e);
        reader.Finish();
        CHECK(reader.answer().stopReason == "length" && reader.answer().done && reader.answer().text == "abc");
    }
    {
        StreamReader reader(Provider::Local);  // an error mid-stream, in both forms
        for (const auto& e : AiEvents("data: {\"error\":{\"message\":\"model requires more system memory\"}}\n\n", 1000)) reader.Event(e);
        CHECK(reader.answer().error == "model requires more system memory");
        StreamReader older(Provider::Local);
        for (const auto& e : AiEvents("data: {\"error\":\"unexpected EOF\"}\n\n", 1000)) older.Event(e);
        CHECK(older.answer().error == "unexpected EOF");
    }

    // Local models: lists, defaults and errors.
    const auto localModels = ParseModels(Provider::Local, R"({"object":"list","data":[
        {"id":"qwen3:8b","object":"model","owned_by":"library"},
        {"id":"text-embedding-nomic-embed-text-v1.5","object":"model"},
        {"id":"llama3.2:latest","object":"model"},{"object":"model"},{"id":"mxbai-embed-large:latest"},{"id":"embedder-chat"}]})");
    CHECK(localModels.size() == 3 && localModels[0].id == "qwen3:8b" && localModels[1].name == "llama3.2:latest" &&
          localModels[2].id == "embedder-chat");
    CHECK(DefaultModel(Provider::Local, localModels) == "qwen3:8b" && DefaultModel(Provider::Local, {}).empty());
    CHECK(DefaultModel(Provider::Local, localModels, "llama3.2:latest") == "llama3.2:latest");
    CHECK(DefaultModel(Provider::Local, localModels, "not-in-list") == "qwen3:8b");
    {
        // Foundry Local's state file: matches by scheme, port, base and host (with loopback names treated alike).
        Server fl, flLocalhost, flV6, flOtherPort, flSecure, flBase, flRemote;
        CHECK(ParseServer("http://127.0.0.1:5272", fl));
        CHECK(ParseServer("http://localhost:5272", flLocalhost));
        CHECK(ParseServer("http://[::1]:5272", flV6));
        CHECK(ParseServer("http://127.0.0.1:11434", flOtherPort));
        CHECK(ParseServer("https://127.0.0.1:5272", flSecure));
        CHECK(ParseServer("http://127.0.0.1:5272/fl", flBase));
        CHECK(ParseServer("http://GPU-Box:5272/fl", flRemote));
        const std::string state = R"({"url":"http://127.0.0.1:5272/v1","model":"qwen2.5-0.5b-instruct-generic-cpu:4"})";
        CHECK(ServedModel(state, fl) == "qwen2.5-0.5b-instruct-generic-cpu:4");
        CHECK(ServedModel(state, flLocalhost) == "qwen2.5-0.5b-instruct-generic-cpu:4");
        CHECK(ServedModel(state, flV6) == "qwen2.5-0.5b-instruct-generic-cpu:4");
        CHECK(ServedModel(state, flOtherPort).empty() && ServedModel(state, flSecure).empty() &&
              ServedModel(state, flBase).empty() && ServedModel(state, flRemote).empty());
        CHECK(ServedModel(R"({"url":"http://gpu-box:5272/fl","model":"phi-4-mini"})", flRemote) == "phi-4-mini");
        CHECK(ServedModel("", fl).empty() && ServedModel("not json", fl).empty() &&
              ServedModel(R"({"url":"not://valid","model":"x"})", fl).empty() &&
              ServedModel(R"({"url":"http://127.0.0.1:5272"})", fl).empty());
    }
    CHECK(ParseModels(Provider::Local, R"({"object":"list","data":[]})").empty() && ParseModels(Provider::Local, "not json").empty());
    CHECK(ErrorText(Provider::Local, 404, R"({"error":{"message":"model \"mistral\" not found, try pulling it first","type":"api_error"}})")
              .rfind("The local server doesn't have that model (for Ollama, `ollama pull`", 0) == 0);
    CHECK(ErrorText(Provider::Local, 404, "404 page not found").rfind("Nothing at that address takes chat requests", 0) == 0);
    CHECK(ErrorText(Provider::Local, 401, R"({"error":"Unauthorized"})") ==
          "The local server wants an API key: enter the one it was given in Settings. (HTTP 401) Unauthorized");
    CHECK(ErrorText(Provider::Local, 500, R"({"error":{"message":"out of memory"}})").find("(HTTP 500) out of memory") != std::string::npos);
    CHECK(ErrorText(Provider::Local, 400, R"({"error":{"message":"Model phi-4-mini must be loaded before inference"}})")
              .rfind("Foundry Local has that model but hasn't loaded it:", 0) == 0);
    CHECK(ErrorText(Provider::Local, 400, R"({"error":{"message":"bad"}})") == "(HTTP 400) bad");

    // Tools: a command run in a session the user granted, offered to each provider, called, and answered.
    Tool run;
    run.name = "run_command";
    run.description = "Runs a command.";
    CHECK(Json::Parse(R"({"type":"object","properties":{"command":{"type":"string"},"why":{"type":"string"}},"required":["command","why"]})",
                      run.schema));
    ToolResult ran;
    ran.name = "run_command";
    ran.content = "file.txt";
    ToolResult refused = ran;
    refused.content = "The user declined to run it.";
    refused.error = true;
    {
        // Anthropic: tools, tool_use blocks streamed, and tool_result blocks back.
        const std::string stream =
            "event: message_start\ndata: {\"type\":\"message_start\",\"message\":{\"model\":\"claude-opus-5-5\",\"usage\":{\"input_tokens\":9}}}\n\n"
            "data: {\"type\":\"content_block_start\",\"index\":0,\"content_block\":{\"type\":\"text\",\"text\":\"\"}}\n\n"
            "data: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"text_delta\",\"text\":\"Looking.\"}}\n\n"
            "data: {\"type\":\"content_block_start\",\"index\":1,\"content_block\":{\"type\":\"tool_use\",\"id\":\"toolu_1\",\"name\":\"run_command\",\"input\":{}}}\n\n"
            "data: {\"type\":\"content_block_delta\",\"index\":1,\"delta\":{\"type\":\"input_json_delta\",\"partial_json\":\"{\\\"command\\\": \\\"di\"}}\n\n"
            "data: {\"type\":\"content_block_delta\",\"index\":1,\"delta\":{\"type\":\"input_json_delta\",\"partial_json\":\"r\\\", \\\"why\\\": \\\"see\\\"}\"}}\n\n"
            "data: {\"type\":\"message_delta\",\"delta\":{\"stop_reason\":\"tool_use\"},\"usage\":{\"output_tokens\":30}}\n\n"
            "data: {\"type\":\"message_stop\"}\n\n";
        StreamReader reader(Provider::Anthropic);
        for (const auto& e : AiEvents(stream, 7)) reader.Event(e);
        reader.Finish();
        const Answer& a = reader.answer();
        CHECK(a.text == "Looking." && a.stopReason == "tool_use" && a.toolCalls.size() == 1);
        if (a.toolCalls.size() == 1)
            CHECK(a.toolCalls[0].id == "toolu_1" && a.toolCalls[0].name == "run_command" && a.toolCalls[0].input["command"].asString() == "dir" &&
                  a.toolCalls[0].input["why"].asString() == "see");
        Request q;
        q.provider = Provider::Anthropic;
        q.model = "claude-opus-5-5";
        q.tools.push_back(run);
        q.turns.push_back({true, "list files", Json()});
        q.turns.push_back({false, a.text, a.content, {}, a.toolCalls});
        Turn back{true, "", Json()};
        ran.id = "toolu_1";
        back.results.push_back(ran);
        q.turns.push_back(back);
        Json sent;
        CHECK(Json::Parse(RequestBody(q), sent));
        CHECK(sent["tools"].size() == 1 && sent["tools"].at(0)["name"].asString() == "run_command" &&
              sent["tools"].at(0)["input_schema"]["required"].size() == 2);
        CHECK(sent["messages"].at(1)["content"].at(1)["type"].asString() == "tool_use" &&
              sent["messages"].at(1)["content"].at(1)["input"]["command"].asString() == "dir");
        const Json& results = sent["messages"].at(2)["content"];
        CHECK(results.size() == 1 && results.at(0)["type"].asString() == "tool_result" && results.at(0)["tool_use_id"].asString() == "toolu_1" &&
              results.at(0)["content"].asString() == "file.txt" && !results.at(0).has("is_error"));
        // Declined, with words from the user as well.
        q.turns.back().results[0] = refused;
        q.turns.back().results[0].id = "toolu_1";
        q.turns.back().text = "not that one";
        CHECK(Json::Parse(RequestBody(q), sent) && sent["messages"].at(2)["content"].at(0)["is_error"].asBool() &&
              sent["messages"].at(2)["content"].at(1)["text"].asString() == "not that one");
        // No tools when none are offered.
        q.tools.clear();
        CHECK(Json::Parse(RequestBody(q), sent) && !sent.has("tools"));
    }
    {
        // Gemini: functionDeclarations, a functionCall part kept with its signature, and functionResponse back.
        const std::string stream =
            "data: {\"candidates\":[{\"content\":{\"role\":\"model\",\"parts\":[{\"functionCall\":{\"name\":\"run_command\",\"args\":{\"command\":\"ls\",\"why\":\"see\"}},\"thoughtSignature\":\"sig1\"}]},\"finishReason\":\"STOP\"}],\"modelVersion\":\"gemini-3.8-flash\"}\n\n";
        StreamReader reader(Provider::Gemini);
        for (const auto& e : AiEvents(stream, 5)) reader.Event(e);
        reader.Finish();
        const Answer& a = reader.answer();
        CHECK(a.text.empty() && a.toolCalls.size() == 1 && a.content.size() == 1);
        if (a.toolCalls.size() == 1)
            CHECK(a.toolCalls[0].id == "call_1" && a.toolCalls[0].name == "run_command" && a.toolCalls[0].input["command"].asString() == "ls");
        CHECK(a.content.at(0)["thoughtSignature"].asString() == "sig1" && a.content.at(0)["functionCall"]["name"].asString() == "run_command");
        Request q;
        q.provider = Provider::Gemini;
        q.model = "gemini-3.8-flash";
        q.tools.push_back(run);
        q.turns.push_back({true, "list files", Json()});
        q.turns.push_back({false, a.text, a.content, {}, a.toolCalls});
        Turn back{true, "", Json()};
        ran.id = "call_1";
        back.results.push_back(ran);
        q.turns.push_back(back);
        Json sent;
        CHECK(Json::Parse(RequestBody(q), sent));
        const Json& f = sent["tools"].at(0)["functionDeclarations"].at(0);
        CHECK(f["name"].asString() == "run_command" && f["parameters"]["type"].asString() == "object");
        CHECK(sent["contents"].at(1)["parts"].at(0)["thoughtSignature"].asString() == "sig1");
        const Json& part = sent["contents"].at(2)["parts"];
        CHECK(sent["contents"].at(2)["role"].asString() == "user" && part.size() == 1 &&
              part.at(0)["functionResponse"]["name"].asString() == "run_command" && !part.at(0)["functionResponse"].has("id") &&
              part.at(0)["functionResponse"]["response"]["output"].asString() == "file.txt");
        q.turns.back().results[0] = refused;
        q.turns.back().results[0].id = "fc-7";  // an id Gemini gave goes back
        CHECK(Json::Parse(RequestBody(q), sent) && sent["contents"].at(2)["parts"].at(0)["functionResponse"]["id"].asString() == "fc-7" &&
              sent["contents"].at(2)["parts"].at(0)["functionResponse"]["response"]["error"].asString() == "The user declined to run it.");
        // Text and a call together: the text part first, then the call.
        StreamReader both(Provider::Gemini);
        for (const auto& e : AiEvents("data: {\"candidates\":[{\"content\":{\"parts\":[{\"text\":\"Checking.\"},{\"functionCall\":{\"id\":\"fc-9\",\"name\":\"run_command\",\"args\":{\"command\":\"pwd\"}}}]}}]}\n\n", 1000))
            both.Event(e);
        both.Finish();
        CHECK(both.answer().text == "Checking." && both.answer().content.size() == 2 && both.answer().toolCalls.size() == 1 &&
              both.answer().toolCalls[0].id == "fc-9");
    }
    {
        // Local: tools as functions, tool_calls in pieces (LM Studio) or whole (Ollama), and tool messages back.
        const std::string pieces =
            "data: {\"choices\":[{\"delta\":{\"role\":\"assistant\",\"tool_calls\":[{\"index\":0,\"id\":\"c-1\",\"type\":\"function\",\"function\":{\"name\":\"run_command\",\"arguments\":\"\"}}]}}]}\n\n"
            "data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,\"function\":{\"arguments\":\"{\\\"command\\\":\"}}]}}]}\n\n"
            "data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,\"function\":{\"arguments\":\"\\\"uname -a\\\",\\\"why\\\":\\\"os\\\"}\"}}]}}]}\n\n"
            "data: {\"choices\":[{\"delta\":{},\"finish_reason\":\"tool_calls\"}]}\n\ndata: [DONE]\n\n";
        StreamReader reader(Provider::Local);
        for (const auto& e : AiEvents(pieces, 3)) reader.Event(e);
        reader.Finish();
        const Answer& a = reader.answer();
        CHECK(a.stopReason == "tool_calls" && a.toolCalls.size() == 1 && a.text.empty());
        if (a.toolCalls.size() == 1)
            CHECK(a.toolCalls[0].id == "c-1" && a.toolCalls[0].name == "run_command" && a.toolCalls[0].input["command"].asString() == "uname -a");
        StreamReader whole(Provider::Local);  // Ollama: whole, no index or id, arguments as an object
        for (const auto& e : AiEvents("data: {\"choices\":[{\"delta\":{\"content\":\"\",\"tool_calls\":[{\"function\":{\"name\":\"run_command\",\"arguments\":{\"command\":\"ver\"}}},{\"function\":{\"name\":\"run_command\",\"arguments\":\"not json\"}}]},\"finish_reason\":\"tool_calls\"}]}\n\n", 1000))
            whole.Event(e);
        whole.Finish();
        CHECK(whole.answer().toolCalls.size() == 2);
        if (whole.answer().toolCalls.size() == 2)
            CHECK(whole.answer().toolCalls[0].id == "call_1" && whole.answer().toolCalls[0].input["command"].asString() == "ver" &&
                  whole.answer().toolCalls[1].id == "call_2" && whole.answer().toolCalls[1].input.isObject() &&
                  !whole.answer().toolCalls[1].input.has("command"));
        Request q;
        q.provider = Provider::Local;
        q.model = "qwen3:8b";
        q.system = "S";
        q.tools.push_back(run);
        q.turns.push_back({true, "what OS?", Json()});
        q.turns.push_back({false, a.text, a.content, {}, a.toolCalls});
        Turn back{true, "", Json()};
        ran.id = "c-1";
        back.results.push_back(ran);
        q.turns.push_back(back);
        Json sent;
        CHECK(Json::Parse(RequestBody(q), sent));
        CHECK(sent["tools"].at(0)["type"].asString() == "function" && sent["tools"].at(0)["function"]["name"].asString() == "run_command" &&
              sent["tools"].at(0)["function"]["parameters"]["type"].asString() == "object");
        const Json& m = sent["messages"];
        CHECK(m.size() == 4 && m.at(2)["role"].asString() == "assistant" && m.at(2)["tool_calls"].at(0)["id"].asString() == "c-1" &&
              m.at(2)["tool_calls"].at(0)["type"].asString() == "function");
        Json arguments;
        CHECK(Json::Parse(m.at(2)["tool_calls"].at(0)["function"]["arguments"].asString(), arguments) &&
              arguments["command"].asString() == "uname -a");
        CHECK(m.at(3)["role"].asString() == "tool" && m.at(3)["tool_call_id"].asString() == "c-1" && m.at(3)["content"].asString() == "file.txt");
        q.turns.back().results[0] = refused;
        q.turns.back().results[0].id = "c-1";
        q.turns.back().text = "try another way";
        CHECK(Json::Parse(RequestBody(q), sent) && sent["messages"].size() == 5 &&
              sent["messages"].at(3)["content"].asString() == "Error: The user declined to run it." &&
              sent["messages"].at(4)["role"].asString() == "user" && sent["messages"].at(4)["content"].asString() == "try another way");
    }
}

// The floating status message: kept in the terminals' part of the window, off the line being typed on, and up long
// enough to read.
static void TestHostClockLayout() {
    using tn::DistanceToRect;
    using tn::HostClockHidden;
    using tn::PlaceHostClock;
    const RectF content{100.0f, 50.0f, 900.0f, 650.0f};
    // Top right of the terminal area, the margin in from its edges.
    RectF c = PlaceHostClock(content, 120.0f, 24.0f);
    CHECK(c.right == 894.0f && c.left == 774.0f && c.top == 56.0f && c.bottom == 80.0f);
    c = PlaceHostClock(content, 120.0f, 24.0f, 0.0f);
    CHECK(c.right == 900.0f && c.top == 50.0f);
    // No room: wider than half the area, taller than half, nothing to show, or a broken size.
    CHECK(PlaceHostClock(content, 400.0f, 24.0f).width() == 0.0f);
    CHECK(PlaceHostClock(content, 388.0f, 24.0f).width() == 388.0f);  // exactly half with the margins
    CHECK(PlaceHostClock(RectF{0, 0, 800, 40}, 120.0f, 24.0f).width() == 0.0f);
    CHECK(PlaceHostClock(RectF{}, 120.0f, 24.0f).width() == 0.0f);
    CHECK(PlaceHostClock(RectF{0, 0, -50, -50}, 10.0f, 10.0f).width() == 0.0f);
    CHECK(PlaceHostClock(content, 0.0f, 24.0f).width() == 0.0f);
    CHECK(PlaceHostClock(content, -5.0f, 24.0f).width() == 0.0f);
    CHECK(PlaceHostClock(content, std::nanf(""), 24.0f).width() == 0.0f);
    CHECK(PlaceHostClock(content, 120.0f, std::nanf("")).width() == 0.0f);
    CHECK(PlaceHostClock(content, std::numeric_limits<float>::infinity(), 24.0f).width() == 0.0f);
    CHECK(PlaceHostClock(content, 120.0f, 24.0f, std::nanf("")).width() == 0.0f);
    CHECK(PlaceHostClock(content, 120.0f, 24.0f, -3.0f).width() == 0.0f);

    // Distance from a box: 0 inside and on the edge, straight out from a side, and to a corner.
    const RectF box{100.0f, 100.0f, 200.0f, 130.0f};
    CHECK(DistanceToRect(box, 150.0f, 115.0f) == 0.0f);
    CHECK(DistanceToRect(box, 100.0f, 100.0f) == 0.0f);
    CHECK(DistanceToRect(box, 200.0f, 130.0f) == 0.0f);
    CHECK(DistanceToRect(box, 150.0f, 20.0f) == 80.0f);
    CHECK(DistanceToRect(box, 300.0f, 115.0f) == 100.0f);
    CHECK(DistanceToRect(box, 260.0f, 210.0f) == 100.0f);  // 60 right, 80 down: the 3-4-5 corner

    // Hidden within 100 of it (inside, on the line, the corner), shown just past it and when the mouse is away.
    CHECK(HostClockHidden(box, 150.0f, 115.0f));
    CHECK(HostClockHidden(box, 300.0f, 115.0f));
    CHECK(!HostClockHidden(box, 300.5f, 115.0f));
    CHECK(HostClockHidden(box, 260.0f, 210.0f));
    CHECK(!HostClockHidden(box, 261.0f, 211.0f));
    CHECK(HostClockHidden(box, 150.0f, 0.0f));               // the top of the window, 100 above it
    CHECK(!HostClockHidden(box, -1.0f, -1.0f));              // the mouse has left the window
    CHECK(!HostClockHidden(box, -1.0f, 115.0f));
    CHECK(!HostClockHidden(RectF{}, 0.0f, 0.0f));            // no clock
    CHECK(HostClockHidden(box, 250.0f, 115.0f, 50.0f) && !HostClockHidden(box, 251.0f, 115.0f, 50.0f));
    CHECK(!HostClockHidden(box, std::nanf(""), 115.0f));    // NaN: never "near"
}

static void TestBannerLayout() {
    using tn::BannerDuration;
    using tn::Overlaps;
    using tn::PlaceBanner;
    const RectF area{0.0f, 0.0f, 1000.0f, 600.0f};
    // Nothing to avoid: bottom right, inside the margins.
    RectF r = PlaceBanner(area, 300.0f, 28.0f, nullptr);
    CHECK(r.right == 988.0f && r.left == 688.0f && r.bottom == 592.0f && r.top == 564.0f);
    // A side panel takes the right of the window: the terminals' area ends before it, and so does the message.
    const RectF besidePanel{0.0f, 0.0f, 640.0f, 600.0f};
    r = PlaceBanner(besidePanel, 520.0f, 28.0f, nullptr);
    CHECK(r.right == 628.0f && r.left == 108.0f);
    // The cursor's line at the bottom: the message goes to the top instead.
    const RectF typing{0.0f, 560.0f, 1000.0f, 600.0f};
    r = PlaceBanner(area, 300.0f, 28.0f, &typing);
    CHECK(r.top == 8.0f && r.bottom == 36.0f && r.right == 988.0f && !Overlaps(r, typing));
    // The cursor's line elsewhere: left at the bottom.
    const RectF middle{0.0f, 300.0f, 1000.0f, 340.0f};
    r = PlaceBanner(area, 300.0f, 28.0f, &middle);
    CHECK(r.bottom == 592.0f);
    // Cursor at the top as well as the bottom (a pane two lines high): whichever covers less.
    const RectF shortPane{0.0f, 0.0f, 400.0f, 60.0f};  // not "small": a macro in Windows' headers
    const RectF line{0.0f, 30.0f, 400.0f, 60.0f};
    r = PlaceBanner(shortPane, 200.0f, 28.0f, &line);
    CHECK(r.top == 8.0f);
    // Wider or taller than the area: narrowed to fit it.
    r = PlaceBanner(RectF{0.0f, 0.0f, 200.0f, 30.0f}, 520.0f, 80.0f, nullptr);
    CHECK(r.left == 12.0f && r.right == 188.0f && r.height() == 14.0f && r.bottom == 22.0f);
    CHECK(Overlaps(RectF{0, 0, 10, 10}, RectF{5, 5, 15, 15}) && !Overlaps(RectF{0, 0, 10, 10}, RectF{10, 0, 20, 10}));
    // Long enough to read: at least what was asked, 2 s and 60 ms a character, up to 15 s.
    CHECK(BannerDuration(10, 3500) == 3500);
    CHECK(BannerDuration(100, 3500) == 8000);
    CHECK(BannerDuration(100, 9000) == 9000);
    CHECK(BannerDuration(5000, 3500) == 15000 && BannerDuration(0, 60000) == 15000);
}

#ifdef _WIN32
// A stand-in for a local model's server (Ollama's or LM Studio's OpenAI-compatible API) on loopback, answering each
// connection with the next response given; what each request was is kept.
struct FakeModelServer {
    SOCKET listener = INVALID_SOCKET;
    int port = 0;
    std::vector<std::string> responses, requests;
    std::thread thread;

    bool Start(std::vector<std::string> answers) {
        responses = std::move(answers);
        WSADATA wsa;
        WSAStartup(MAKEWORD(2, 2), &wsa);
        listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (bind(listener, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0 || listen(listener, 4) != 0) return false;
        int len = sizeof(a);
        getsockname(listener, reinterpret_cast<sockaddr*>(&a), &len);
        port = ntohs(a.sin_port);
        thread = std::thread([this] {
            for (const std::string& response : responses) {
                SOCKET c = accept(listener, nullptr, nullptr);
                if (c == INVALID_SOCKET) return;
                // The headers, then as much body as Content-Length says.
                std::string request;
                char buffer[4096];
                size_t need = std::string::npos;
                while (need == std::string::npos || request.size() < need) {
                    const int got = recv(c, buffer, sizeof(buffer), 0);
                    if (got <= 0) break;
                    request.append(buffer, static_cast<size_t>(got));
                    const size_t end = request.find("\r\n\r\n");
                    if (need == std::string::npos && end != std::string::npos) {
                        size_t length = 0;
                        const size_t at = request.find("Content-Length: ");
                        if (at != std::string::npos && at < end) length = std::strtoul(request.c_str() + at + 16, nullptr, 10);
                        need = end + 4 + length;
                    }
                }
                requests.push_back(request);
                // Sent in small pieces, as a model streams.
                for (size_t i = 0; i < response.size(); i += 37) {
                    send(c, response.data() + i, static_cast<int>(std::min<size_t>(37, response.size() - i)), 0);
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
                shutdown(c, SD_SEND);
                closesocket(c);
            }
        });
        return true;
    }
    // Closing the listener first ends an accept still waiting, if a request never came.
    void Stop() {
        if (listener != INVALID_SOCKET) closesocket(listener);
        listener = INVALID_SOCKET;
        if (thread.joinable()) thread.join();
    }
};

static std::string HttpResponse(int status, const std::string& type, const std::string& body) {
    return "HTTP/1.1 " + std::to_string(status) + (status == 200 ? " OK" : " Error") + "\r\nContent-Type: " + type +
           "\r\nContent-Length: " + std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
}

// The assistant's HTTP and a local model's answer read from it, over plain HTTP on loopback.
static void TestLocalModelServer() {
    using namespace tn::ai;
    const std::string stream =
        "data: {\"model\":\"llama3.2:latest\",\"choices\":[{\"index\":0,\"delta\":{\"role\":\"assistant\",\"content\":\"<think>hm</think>Hello\"},\"finish_reason\":null}]}\n\n"
        "data: {\"model\":\"llama3.2:latest\",\"choices\":[{\"index\":0,\"delta\":{\"content\":\" from a local model.\"},\"finish_reason\":\"stop\"}]}\n\n"
        "data: {\"model\":\"llama3.2:latest\",\"choices\":[],\"usage\":{\"prompt_tokens\":11,\"completion_tokens\":6}}\n\n"
        "data: [DONE]\n\n";
    FakeModelServer server;
    CHECK(server.Start({HttpResponse(200, "application/json",
                                     R"({"object":"list","data":[{"id":"phi-4-mini"},{"id":"llama3.2:latest"},{"id":"nomic-embed-text"}]})"),
                        HttpResponse(200, "text/event-stream", stream),
                        HttpResponse(404, "application/json", R"({"error":{"message":"model \"nope\" not found, try pulling it first"}})"),
                        HttpResponse(400, "application/json", R"({"error":{"message":"Model phi-4-mini must be loaded first"}})")}));
    Server where;
    CHECK(ParseServer("http://127.0.0.1:" + std::to_string(server.port), where));

    // The list of models, with the served model from foundry-local.json preferred over the catalog's first entry.
    HttpCall call;
    std::string body, error;
    int status = 0;
    CHECK(call.Run(where.host, where.port, where.secure, "GET", ModelsPath(Provider::Local, where.base), ModelsHeaders(Provider::Local, ""), "",
                   [&](const char* d, size_t n) {
                       body.append(d, n);
                       return true;
                   },
                   status, error));
    const auto models = ParseModels(Provider::Local, body);
    const std::string state = "{\"url\":\"http://localhost:" + std::to_string(server.port) + "\",\"model\":\"llama3.2:latest\"}";
    CHECK(status == 200 && models.size() == 2 && DefaultModel(Provider::Local, models) == "phi-4-mini" &&
          DefaultModel(Provider::Local, models, ServedModel(state, where)) == "llama3.2:latest");

    // A chat, streamed.
    Request r;
    r.provider = Provider::Local;
    r.model = DefaultModel(Provider::Local, models, ServedModel(state, where));
    r.system = "Be brief.";
    r.turns.push_back({true, "Say hello", Json()});
    SseParser parser;
    StreamReader reader(Provider::Local);
    std::string deltas;
    status = 0;
    CHECK(call.Run(where.host, where.port, where.secure, "POST", RequestPath(r), RequestHeaders(r, ""), RequestBody(r),
                   [&](const char* d, size_t n) {
                       std::vector<SseParser::Event> events;
                       parser.Feed(d, n, events);
                       for (const auto& e : events) reader.Event(e, &deltas);
                       return true;
                   },
                   status, error));
    reader.Finish();
    CHECK(status == 200 && reader.answer().text == "Hello from a local model." && deltas == reader.answer().text &&
          reader.answer().inputTokens == 11 && reader.answer().outputTokens == 6 && reader.answer().done);

    // A model the server doesn't have.
    r.model = "nope";
    body.clear();
    status = 0;
    CHECK(call.Run(where.host, where.port, where.secure, "POST", RequestPath(r), RequestHeaders(r, ""), RequestBody(r),
                   [&](const char* d, size_t n) {
                       body.append(d, n);
                       return true;
                   },
                   status, error));
    CHECK(status == 404 && ErrorText(Provider::Local, status, body).rfind("The local server doesn't have that model", 0) == 0);

    // A catalog model that Foundry Local hasn't loaded.
    r.model = "phi-4-mini";
    body.clear();
    status = 0;
    CHECK(call.Run(where.host, where.port, where.secure, "POST", RequestPath(r), RequestHeaders(r, ""), RequestBody(r),
                   [&](const char* d, size_t n) {
                       body.append(d, n);
                       return true;
                   },
                   status, error));
    CHECK(status == 400 && ErrorText(Provider::Local, status, body).rfind("Foundry Local has that model but hasn't loaded it:", 0) == 0);
    server.Stop();

    // What the server was sent: the paths, no key, and the chat as OpenAI's API has it.
    CHECK(server.requests.size() == 4);
    if (server.requests.size() == 4) {
        CHECK(server.requests[0].rfind("GET /v1/models HTTP/1.1\r\n", 0) == 0);
        CHECK(server.requests[1].rfind("POST /v1/chat/completions HTTP/1.1\r\n", 0) == 0 &&
              server.requests[1].find("Authorization") == std::string::npos);
        Json sent;
        const std::string& req = server.requests[1];
        CHECK(Json::Parse(req.substr(req.find("\r\n\r\n") + 4), sent) && sent["model"].asString() == "llama3.2:latest" &&
              sent["messages"].at(0)["role"].asString() == "system" && sent["messages"].at(1)["content"].asString() == "Say hello");
    }

    // Nothing listening: refused at once, with an error, not a hang.
    const int closedPort = server.port;
    status = 0;
    error.clear();
    const auto started = std::chrono::steady_clock::now();
    CHECK(!call.Run("127.0.0.1", closedPort, false, "GET", "/v1/models", "", "", [](const char*, size_t) { return true; }, status, error) &&
          status == 0 && !error.empty());
    CHECK(std::chrono::steady_clock::now() - started < std::chrono::seconds(10) && call.unreachable());

    // Stopped between two requests: the next one doesn't go.
    HttpCall stopped;
    stopped.Stop();
    error.clear();
    CHECK(!stopped.Run("127.0.0.1", closedPort, false, "GET", "/v1/models", "", "", [](const char*, size_t) { return true; }, status, error) &&
          error == "Stopped." && !stopped.unreachable());
}
#endif

// Keys the Kitty keyboard protocol's way.
static void TestKittyKeys() {
    // Not asked for: as usual.
    CHECK(KittyEncode(KittyKey::Enter, 0, kKittyShift, 0).empty());
    // Disambiguate (1): Escape always, and Enter, Tab and Backspace only with modifiers.
    CHECK(KittyEncode(KittyKey::Escape, 0, 0, 1) == "\x1b[27u");
    CHECK(KittyEncode(KittyKey::Enter, 0, 0, 1).empty());
    CHECK(KittyEncode(KittyKey::Enter, 0, kKittyShift, 1) == "\x1b[13;2u");
    CHECK(KittyEncode(KittyKey::Enter, 0, kKittyCtrl, 1) == "\x1b[13;5u");
    CHECK(KittyEncode(KittyKey::Tab, 0, kKittyShift, 1) == "\x1b[9;2u");
    CHECK(KittyEncode(KittyKey::Backspace, 0, kKittyAlt, 1) == "\x1b[127;3u");
    // Text: on its own or with Shift it stays text; Ctrl or Alt make it a code.
    CHECK(KittyEncode(KittyKey::Text, U'a', 0, 1).empty() && KittyEncode(KittyKey::Text, U'a', kKittyShift, 1).empty());
    CHECK(KittyEncode(KittyKey::Text, U'c', kKittyCtrl, 1) == "\x1b[99;5u");
    CHECK(KittyEncode(KittyKey::Text, U'x', kKittyAlt | kKittyShift, 1) == "\x1b[120;4u");
    CHECK(KittyEncode(KittyKey::Text, 0, kKittyCtrl, 1).empty());
    // Report all keys (8): even plain ones.
    CHECK(KittyEncode(KittyKey::Enter, 0, 0, 8) == "\x1b[13u" && KittyEncode(KittyKey::Text, U'a', 0, 8) == "\x1b[97u");
    CHECK(KittyEncode(KittyKey::Text, U'a', kKittyShift, 9) == "\x1b[97;2u");
}

// Synchronized output: an update is held back until it is all there, and not for long.
static void TestSyncGate() {
    SyncGate g;
    CHECK(g.Pass("plain", 0) == "plain" && !g.holding());
    CHECK(g.Pass("before\x1b[?2026hframe 1 ", 10) == "before\x1b[?2026h" && g.holding());
    CHECK(g.Pass("still frame 1 ", 20).empty() && g.holding());
    CHECK(g.Pass("end\x1b[?2026lafter", 30) == "frame 1 still frame 1 end\x1b[?2026lafter" && !g.holding());
    // Two updates in one read, and the end of one split between reads.
    CHECK(g.Pass("\x1b[?2026ha\x1b[?2026l\x1b[?2026hb\x1b[?20", 40) == "\x1b[?2026ha\x1b[?2026l\x1b[?2026h");
    CHECK(g.Pass("26lc", 50) == "b\x1b[?2026lc" && !g.holding());
    // An update that never ends is shown after a while.
    CHECK(g.Pass("\x1b[?2026hstuck", 100) == "\x1b[?2026h");
    CHECK(g.Expire(100 + SyncGate::kMaxHoldMs).empty());
    CHECK(g.Expire(100 + SyncGate::kMaxHoldMs + 1) == "stuck" && !g.holding());
    CHECK(g.Pass("\x1b[?2026hx", 2000) == "\x1b[?2026h" && g.Pass("y", 2000 + SyncGate::kMaxHoldMs + 1) == "xy");
}

static void TestDosBox() {
    using namespace tn::dosbox;
    // Arguments as Windows programs read them back.
    CHECK(QuoteArgument("-c") == "-c" && QuoteArgument("") == "\"\"");
    CHECK(QuoteArgument("mount c \"D:\\My Games\"") == "\"mount c \\\"D:\\My Games\\\"\"");
    CHECK(QuoteArgument("C:\\a b\\") == "\"C:\\a b\\\\\"");
    // DOSBox's command line: C: mounted, then other drives, then the commands.
    CHECK(DosBoxArguments("D:\\dos\\keen", "", {}, {}, false) == "-c \"mount c \\\"D:\\dos\\keen\\\"\" -c c:");
    CHECK(DosBoxArguments("D:\\dos", "D:\\dos\\game.conf", {{'E', "D:\\cd.iso", "iso"}, {'F', "D:\\cd", "cdrom"}},
                          {"CD GAME", "SETUP"}, true) ==
          "-conf D:\\dos\\game.conf -c \"mount c \\\"D:\\dos\\\"\" -c \"imgmount E \\\"D:\\cd.iso\\\" -t iso\" "
          "-c \"mount F \\\"D:\\cd\\\" -t cdrom\" -c c: -c \"CD GAME\" -c SETUP -c exit");
    // Games from settings.json, and the ones that can't be used.
    Json games;
    CHECK(Json::Parse(R"([
        {"name": "Keen", "folder": "D:\\dos\\keen", "commands": ["KEEN1"], "exitAfter": true},
        {"name": "Doom", "folder": "D:\\dos\\doom", "emulator": "staging", "mounts": [{"drive": "d", "path": "D:\\iso\\doom.iso", "type": "iso"}]},
        {"name": "Keen", "folder": "D:\\other"},
        {"name": "No folder"},
        {"name": "Bad emulator", "folder": "D:\\x", "emulator": "my dosbox"},
        {"name": "Portable", "folder": "D:\\x", "emulator": "portable"},
        {"name": "Bad drive", "folder": "D:\\x", "mounts": [{"drive": "c", "path": "D:\\y"}]},
        {"name": "Bad command", "folder": "D:\\x", "commands": ["A\"B"]}])", games));
    std::vector<std::string> warnings;
    const auto list = ParseGames(games, &warnings);
    CHECK(list.size() == 3 && warnings.size() == 5);
    CHECK(list.size() == 3 && list[0].name == "Keen" && list[0].exitAfter && (list[0].commands == std::vector<std::string>{"KEEN1"}));
    CHECK(list.size() == 3 && list[1].emulator == "staging" && list[1].mounts.size() == 1 && list[1].mounts[0].drive == 'D' &&
          list[1].mounts[0].type == "iso");
    CHECK(list.size() == 3 && list[2].emulator == "portable");
    // Installs named in settings.
    Json emulators;
    CHECK(Json::Parse(R"([{"id": "portable", "name": "Portable DOSBox", "path": "D:\\dosbox\\dosbox.exe"},
        {"id": "nopath"}, {"id": "bad id", "path": "x"}, {"id": "portable", "path": "y"}, {"id": "plain", "path": "z"}])", emulators));
    warnings.clear();
    const auto custom = ParseEmulators(emulators, &warnings);
    CHECK(custom.size() == 2 && warnings.size() == 3);
    CHECK(custom.size() == 2 && custom[0] == (CustomEmulator{"portable", "Portable DOSBox", "D:\\dosbox\\dosbox.exe"}));
    CHECK(custom.size() == 2 && custom[1].name == "plain");
}

static void TestShellPaths() {
    using namespace tn::filesearch;
    CHECK(ShellOf("wsl", "wsl.exe -d Ubuntu --cd ~") == ShellKind::Wsl);
    CHECK(ShellOf("local", "\"C:\\Program Files\\Git\\bin\\bash.exe\" --login -i") == ShellKind::GitBash);
    CHECK(ShellOf("local", "powershell.exe") == ShellKind::PowerShell && ShellOf("local", "pwsh.exe -NoLogo") == ShellKind::PowerShell);
    CHECK(ShellOf("local", "cmd.exe") == ShellKind::Cmd && ShellOf("local", "") == ShellKind::PowerShell);
    CHECK(ShellOf("ssh", "ssh.exe web") == ShellKind::Other);

    CHECK(PathForShell("C:\\work\\a.txt", ShellKind::Wsl) == "/mnt/c/work/a.txt");
    CHECK(PathForShell("D:\\My Files\\it's.txt", ShellKind::Wsl) == "'/mnt/d/My Files/it'\\''s.txt'");
    CHECK(PathForShell("C:\\", ShellKind::Wsl) == "/mnt/c/");
    CHECK(PathForShell("C:\\cost $HOME.txt", ShellKind::Wsl) == "'/mnt/c/cost $HOME.txt'");
    CHECK(PathForShell("C:\\work", ShellKind::GitBash) == "/c/work");
    CHECK(PathForShell("C:\\work\\a.txt", ShellKind::PowerShell) == "C:\\work\\a.txt");
    CHECK(PathForShell("C:\\My Files\\it's", ShellKind::PowerShell) == "'C:\\My Files\\it''s'");
    CHECK(PathForShell("C:\\work\\a.txt", ShellKind::Cmd) == "C:\\work\\a.txt");
    CHECK(PathForShell("C:\\A & B\\x", ShellKind::Cmd) == "\"C:\\A & B\\x\"");
    CHECK(PathForShell("\\\\server\\share\\x", ShellKind::Wsl) == "//server/share/x");
    CHECK(PathForShell("C:\\it\xE2\x80\x99s", ShellKind::PowerShell) == "'C:\\it\xE2\x80\x99\xE2\x80\x99s'");
    CHECK(DroppedPath("C:\\cost $HOME.txt", ShellKind::PowerShell) == "'C:\\cost $HOME.txt'");
    CHECK(DroppedPath("C:\\cost $HOME.txt", ShellKind::GitBash) == "'/c/cost $HOME.txt'");
    CHECK(DroppedPath("C:\\two.txt", ShellKind::Cmd) == "\"C:\\two.txt\"" && DroppedPath("C:\\two.txt", ShellKind::Other) == "\"C:\\two.txt\"");
    CHECK(CdCommand("D:\\src", ShellKind::Cmd) == "cd /d D:\\src");
    CHECK(CdCommand("D:\\my src", ShellKind::Wsl) == "cd '/mnt/d/my src'");
    CHECK(CdCommand("D:\\src", ShellKind::PowerShell) == "cd -LiteralPath D:\\src");
    // A file: link: a full path on a drive of this computer, and nothing on another computer however it is written.
    CHECK(LocalPathFromFileUri("file:///C:/my%20docs/a.txt") == "C:\\my docs\\a.txt");
    CHECK(LocalPathFromFileUri("FILE://localhost/D:/x") == "D:\\x" && LocalPathFromFileUri("file:///C:/") == "C:\\");
    for (const char* bad : {"file://server/share/x.exe", "file://///server/share/x.exe", "file:///\\\\server\\share\\x.exe",
                            "file:///%5C%5Cserver/share", "file:///", "file:///C:", "file:///C:x", "file:///etc/passwd",
                            "file:///C:/a.txt:hidden", "file:///C:/a%00.txt", "file:///%5C%5C%3F%5CC:/a", "http://C:/x", ""})
        CHECK(LocalPathFromFileUri(bad).empty());
    // What is typed into a session can't end bracketed paste's marks, or press keys it doesn't show.
    CHECK(PasteBytes("ls -l", true) == "\x1b[200~ls -l\x1b[201~" && PasteBytes("ls -l", false) == "ls -l");
    CHECK(PasteBytes("a\x1b[201~\rcalc", true) == "\x1b[200~a[201~\rcalc\x1b[201~");
    CHECK(PasteBytes("a\xC2\x9B" "201~b\xC2\xA9", true) == "\x1b[200~a201~b\xC2\xA9\x1b[201~");
    // Launch arguments go a line each: a line break in one can't start another.
    CHECK(ParseLaunchArgs({"x", "--dir", "C:\\a\nProduction", "--profile", "P"}).dir.empty());
    // A remote path that any server's shell takes as only itself.
    CHECK(prsync::PlainRemotePath("/srv/my app/src/a-b_c.d+1.ts") && prsync::PlainRemotePath("~/x"));
    for (const char* bad : {"", "a&calc", "a|b", "%PATH%", "a'b", "a\"b", "a;b", "a$(x)", "a`b", "a\nb", "a\\b", "a\xE2\x80\x99" "b"})
        CHECK(!prsync::PlainRemotePath(bad));
}

static void TestFallbackSearch() {
    using namespace tn::filesearch;
    // Query parsing: words, quotes, extensions, folder/file filters.
    {
        const ParsedQuery empty = ParseQuery(L"   \t  ");
        CHECK(empty.empty());
        const ParsedQuery q = ParseQuery(L"\"my report\" ext:cpp;.H;log folder:src");
        CHECK(!q.empty() && q.foldersOnly && !q.filesOnly);
        CHECK(q.terms.size() == 2 && q.terms[0] == L"my report" && q.terms[1] == L"src");
        CHECK(q.extensions.size() == 3 && q.extensions[0] == L"cpp" && q.extensions[1] == L"h" && q.extensions[2] == L"log");
        const ParsedQuery files = ParseQuery(L"file:main*.cpp");
        CHECK(files.filesOnly && !files.foldersOnly && files.terms.size() == 1 && files.terms[0] == L"main*.cpp");
    }

    // Wildcards and matching.
    CHECK(WildcardMatch(L"Main_Test.cpp", L"main_*.CPP"));
    CHECK(WildcardMatch(L"a.txt", L"?.txt") && !WildcardMatch(L"ab.txt", L"?.txt"));
    CHECK(WildcardMatch(L"foobarbaz", L"*bar*") && !WildcardMatch(L"foobarbaz", L"*qux*"));
    CHECK(MatchesQuery(ParseQuery(L"foo bar"), L"MyFooBar.txt", L"C:\\work", false));
    CHECK(!MatchesQuery(ParseQuery(L"foo baz"), L"MyFooBar.txt", L"C:\\work", false));
    CHECK(MatchesQuery(ParseQuery(L"ext:cpp;h"), L"App.CPP", L"C:\\work", false));
    CHECK(!MatchesQuery(ParseQuery(L"ext:cpp;h"), L"App.cpp", L"C:\\work", true));  // folders have no file extension match
    CHECK(MatchesQuery(ParseQuery(L"folder:src"), L"src", L"C:\\work", true));
    CHECK(!MatchesQuery(ParseQuery(L"folder:src"), L"src.txt", L"C:\\work", false));
    CHECK(MatchesQuery(ParseQuery(L"file:notes"), L"notes.md", L"C:\\work", false));
    CHECK(!MatchesQuery(ParseQuery(L"file:notes"), L"notes", L"C:\\work", true));
    CHECK(MatchesQuery(ParseQuery(L"sub/alpha"), L"alpha.txt", L"C:\\work\\sub", false));
    CHECK(MatchesQuery(ParseQuery(L"*.log"), L"app.log", L"C:\\work", false));

    // Windows Search SQL generation and escaping (indexed CONTAINS for word tokens, FileExtension for *.ext).
    {
        CHECK(BuildWindowsSearchSql(ParseQuery(L""), 50).empty());
        const std::wstring sql = BuildWindowsSearchSql(ParseQuery(L"it's 100%_a[1] ext:txt;md file:"), 50);
        CHECK(sql.find(L"SELECT TOP 100 ") == 0);
        CHECK(sql.find(L"SCOPE='file:'") != std::wstring::npos);
        CHECK(sql.find(L"System.ItemType <> 'Directory'") != std::wstring::npos);
        CHECK(sql.find(L"System.FileExtension = '.txt' OR System.FileExtension = '.md'") != std::wstring::npos);
        CHECK(sql.find(L"CONTAINS(System.ItemName, '\"it*\"')") != std::wstring::npos);
        CHECK(sql.find(L"CONTAINS(System.ItemName, '\"100*\"')") != std::wstring::npos);
        const std::wstring extSql = BuildWindowsSearchSql(ParseQuery(L"*.cpp"), 50);
        CHECK(extSql.find(L"System.FileExtension = '.cpp'") != std::wstring::npos);
        const std::wstring symSql = BuildWindowsSearchSql(ParseQuery(L"--- %_["), 50);
        CHECK(symSql.find(L"System.ItemName LIKE '%[%][_][[]%'") != std::wstring::npos);
        const std::wstring wsql = BuildWindowsSearchSql(ParseQuery(L"sub/foo*.cpp folder:"), 500);
        CHECK(wsql.find(L"SELECT TOP 500 ") == 0);
        CHECK(wsql.find(L"System.ItemType = 'Directory'") != std::wstring::npos);
        CHECK(wsql.find(L"CONTAINS(System.ItemPathDisplay, '\"sub*\"')") != std::wstring::npos);
        CHECK(wsql.find(L"CONTAINS(System.ItemPathDisplay, '\"foo*\"')") != std::wstring::npos);
    }

    // Session working directory normalization.
    CHECK(LocalFolderFromCwd("C:\\work\\repo\\") == L"C:\\work\\repo");
    CHECK(LocalFolderFromCwd("C:\\") == L"C:\\");
    CHECK(LocalFolderFromCwd("\\\\wsl.localhost\\Ubuntu\\home\\me\\") == L"\\\\wsl.localhost\\Ubuntu\\home\\me");
    CHECK(LocalFolderFromCwd("/mnt/c/Users/test") == L"C:\\Users\\test");
    CHECK(LocalFolderFromCwd("/mnt/d") == L"D:\\");
    CHECK(LocalFolderFromCwd("/home/user/repo").empty());
    CHECK(LocalFolderFromCwd("").empty());

    // Directory scan and FallbackSearch against a real temporary folder tree.
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / L"tn_fallback_scan_unit_test";
    std::error_code ec;
    fs::remove_all(root, ec);
    CHECK(fs::create_directories(root / L"sub" / L"nested", ec));
    CHECK(fs::create_directories(root / L"notes_dir", ec));
    {
        std::ofstream(root / L"sub" / L"nested" / L"alpha_notes.log") << "a";
        std::ofstream(root / L"sub" / L"beta.cpp") << "b";
        std::ofstream(root / L"sub" / L"readme.md") << "r";
    }
    const std::wstring rootW = root.wstring();
    std::vector<Hit> hits;
    CHECK(DirectoryScanSearch(L"notes", rootW, 50, hits) && hits.size() == 2);
    CHECK(DirectoryScanSearch(L"notes ext:log", rootW, 50, hits) && hits.size() == 1 && hits[0].name == L"alpha_notes.log" &&
          !hits[0].isFolder);
    CHECK(DirectoryScanSearch(L"folder:notes", rootW, 50, hits) && hits.size() == 1 && hits[0].name == L"notes_dir" &&
          hits[0].isFolder);
    CHECK(DirectoryScanSearch(L"file:notes", rootW, 50, hits) && hits.size() == 1 && !hits[0].isFolder);
    CHECK(DirectoryScanSearch(L"nested/alpha", rootW, 50, hits) && hits.size() == 1 && hits[0].name == L"alpha_notes.log");
    CHECK(DirectoryScanSearch(L"*.cpp", rootW, 50, hits) && hits.size() == 1 && hits[0].name == L"beta.cpp");
    CHECK(DirectoryScanSearch(L"sub", rootW, 1, hits) && hits.size() == 1);  // maxResults cap
    std::atomic<bool> cancelled{true};
    CHECK(DirectoryScanSearch(L"notes", rootW, 50, hits, &cancelled) && hits.empty());
    CHECK(!DirectoryScanSearch(L"notes", (root / L"does_not_exist").wstring(), 50, hits));

    FallbackSource source = FallbackSource::None;
    std::wstring error;
    CHECK(FallbackSearch(L"alpha_notes ext:log", rootW, 50, hits, source, error));
    CHECK(hits.size() == 1 && hits[0].name == L"alpha_notes.log" &&
          (source == FallbackSource::FolderScan || source == FallbackSource::Both));
#ifdef _WIN32
    // Windows Search query directly: must not crash or leak whether WSearch is running or stopped.
    std::vector<Hit> wsHits;
    std::wstring wsError;
    const bool wsOk = WindowsSearch(L"tn-no-such-file-anywhere-9c2e", 10, wsHits, wsError);
    CHECK(wsOk ? wsHits.empty() : !wsError.empty());
#endif
    fs::remove_all(root, ec);
}

#ifdef _WIN32
// Against Everything itself, when TN_EVERYTHING_TEST is set and it is running.
static void TestEverythingLive() {
    if (GetEnvironmentVariableW(L"TN_EVERYTHING_TEST", nullptr, 0) == 0) return;
    using namespace tn::everything;
    CHECK(EverythingRunning());
    std::vector<Hit> hits;
    std::wstring error;
    CHECK(EverythingSearch(L"core_tests.cpp", 50, hits, error));
    bool found = false;
    for (const Hit& h : hits)
        if (h.name == L"core_tests.cpp" && !h.isFolder && h.folder.find(L"Termi-nous") != std::wstring::npos) found = true;
    CHECK(found);
    CHECK(EverythingSearch(L"folder:Termi-nous", 50, hits, error) && !hits.empty() && hits[0].isFolder);
    const size_t folders = hits.size();
    CHECK(EverythingSearch(L"tn-no-such-file-anywhere-7f3a", 10, hits, error) && hits.empty());
    std::printf("Everything: %zu folders named Termi-nous\n", folders);
}
#endif

static void TestTelnetHosts() {
    Json own, shared;
    CHECK(Json::Parse(R"([{"name": "Lab", "host": "10.0.0.9", "port": 2323}, {"name": "Bad", "host": "-x"}])", own));
    CHECK(Json::Parse(R"([{"name": "Web", "host": "web"},
        {"name": "Switch", "protocol": "telnet", "host": "10.0.0.2"},
        {"name": "Lab", "protocol": "telnet", "host": "old"}])", shared));
    std::vector<std::string> warnings;
    bool legacy = false;
    auto hosts = LoadTelnetHosts(own, shared, &warnings, &legacy);
    CHECK(legacy && warnings.size() == 1);
    CHECK(hosts.size() == 2 && hosts[0].name == "Lab" && hosts[0].host == "10.0.0.9" && hosts[0].port == 2323);
    CHECK(hosts.size() == 2 && hosts[1].name == "Switch" && hosts[1].port == 23);
    const Json rest = WithoutTelnetHosts(shared);
    CHECK(rest.size() == 1 && rest.at(0)["name"].asString() == "Web");
    Json saved = Json::MakeArray();
    for (const auto& h : hosts) saved.push(TelnetHostToJson(h));
    CHECK(LoadTelnetHosts(saved, rest, nullptr, &legacy) == hosts && !legacy);
    TelnetHost h{"Router", "192.168.1.1", 23};
    CHECK(ValidateTelnetHost(h).empty());
    h.port = 0;
    CHECK(!ValidateTelnetHost(h).empty());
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
// The telnet plugin's client, as a session; the port is in the profile's plugin id.
class TelnetTestSession : public ISession {
public:
    TelnetTestSession(const Profile& p, std::function<void(const char*, size_t)> onData, std::function<void(int)> onExit)
        : client_("127.0.0.1", std::atoi(p.pluginProfile.c_str()), std::move(onData), std::move(onExit)) {}
    bool Start(int cols, int rows, std::string*) override { return client_.Start(cols, rows); }
    void Write(const std::string& data) override { client_.Write(data); }
    void Resize(int cols, int rows) override { client_.Resize(cols, rows); }
    void Terminate() override { client_.Close(); }
    bool IsAlive() const override { return client_.alive(); }
    int ExitCode() const override { return client_.exitCode(); }

private:
    TelnetClient client_;
};

// A real connection to a server on this machine.
static void TestTelnetSession() {
    SetPluginSessionFactory([](const Profile& p, std::function<void(const char*, size_t)> onData,
                               std::function<void(int)> onExit) -> std::unique_ptr<ISession> {
        return std::make_unique<TelnetTestSession>(p, std::move(onData), std::move(onExit));
    });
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
    prof.type = ProfileType::Plugin;
    prof.plugin = "telnet";
    prof.pluginProfile = std::to_string(ntohs(address.sin_port));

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
    {  // A flood of output waits for the window, which takes it a slice at a time, rather than queueing without end.
        PaneSession pane(1, prof, 80, 24, 1000, {}, "");
        CHECK(pane.Start(nullptr));
        SOCKET peer = accept(listener, nullptr, nullptr);
        const size_t total = size_t(64) << 20;
        std::atomic<size_t> sent{0};
        std::thread sender([&] {
            const std::string block(64 * 1024, 'y');
            while (sent < total) {
                const int n = send(peer, block.data(), static_cast<int>(block.size()), 0);
                if (n <= 0) return;
                sent += static_cast<size_t>(n);
            }
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        CHECK(sent < total);  // held up, as nothing has been drained
        CHECK(pane.HasPendingOutput());
        CHECK(pane.DrainOutput(true, nullptr, 4096) && pane.HasPendingOutput());  // a slice, and more left
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
        while ((sent < total || pane.HasPendingOutput()) && std::chrono::steady_clock::now() < deadline)
            if (!pane.DrainOutput(true, nullptr, 64 * 1024)) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        CHECK(sent == total && !pane.HasPendingOutput());  // all of it came, as it was taken
        sender.join();
        closesocket(peer);
    }
    {  // Closed while its reader waits for room: it still closes, at once.
        auto pane = std::make_unique<PaneSession>(1, prof, 80, 24, 1000, std::vector<Trigger>{}, "");
        CHECK(pane->Start(nullptr));
        SOCKET peer = accept(listener, nullptr, nullptr);
        std::thread sender([&] {
            const std::string block(64 * 1024, 'y');
            while (send(peer, block.data(), static_cast<int>(block.size()), 0) > 0) {
            }
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        const auto start = std::chrono::steady_clock::now();
        pane.reset();
        CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(3));
        closesocket(peer);
        sender.join();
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
    SetPluginSessionFactory(nullptr);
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

// A password typed by a plugin reaches the shell but not the command history, and what was typed before it isn't
// recorded as a command either.
static void TestSecretInput() {
    Profile prof = CmdProfile("cmd.exe /d");
    prof.commandHistory = true;
    PaneSession p(1, prof, 80, 24, 1000, {}, "");
    CHECK(p.Start(nullptr));
    p.SendInput("echo one\r");
    p.SendInput("sudo-ish ");
    p.SendSecret("tn-secret-7f3a\r");
    p.SendInput("echo two\r");
    CHECK((p.commandHistory() == std::vector<std::string>{"echo one", "echo two"}));
    p.SendCommandLine("exit 3");
    CHECK(WaitForExit(p, 5000) && p.exitCode() == 3);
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

static void TestCloudDiscovery() {
    using namespace tn::cloud;

    // 1. Settings parsing & sanitization (rejects flags / injection values).
    {
        Json j;
        CHECK(Json::Parse(R"({
            "hyperv": true,
            "awsSsm": true,
            "azure": false,
            "gcp": true,
            "hypervMode": "vmconnect",
            "awsProfile": "prod-admin",
            "awsRegion": "ap-northeast-1",
            "azureBastion": "corp-bastion",
            "azureBastionResourceGroup": "net-rg",
            "azureAuthType": "AAD",
            "azureUser": "azureuser",
            "gcpProject": "my-gcp-proj-1",
            "gcpZone": "us-central1-a"
        })", j));
        const CloudSettings s = ParseCloudSettings(j);
        CHECK(s.hyperv && s.awsSsm && !s.azure && s.gcp);
        CHECK(s.hypervMode == "vmconnect" && s.awsProfile == "prod-admin" && s.awsRegion == "ap-northeast-1");
        CHECK(s.azureBastion == "corp-bastion" && s.azureBastionResourceGroup == "net-rg" &&
              s.azureAuthType == "AAD" && s.azureUser == "azureuser");
        CHECK(s.gcpProject == "my-gcp-proj-1" && s.gcpZone == "us-central1-a");

        Json bad;
        CHECK(Json::Parse(R"({
            "hypervMode": "evil",
            "awsProfile": "--evil-flag",
            "awsRegion": "us-east-1; whoami",
            "azureBastion": "bastion & calc",
            "azureAuthType": "magic",
            "azureUser": "-oProxyCommand=bad",
            "gcpProject": "../bad"
        })", bad));
        const CloudSettings bs = ParseCloudSettings(bad);
        CHECK(bs.hypervMode == "psdirect" && bs.awsProfile.empty() && bs.awsRegion.empty() &&
              bs.azureBastion.empty() && bs.azureAuthType == "ssh-key" && bs.azureUser.empty() &&
              bs.gcpProject.empty());
    }

    // 2. Validators reject injection attempts and leading hyphens.
    CHECK(IsHyperVVmName("Ubuntu 24.04 Dev"));
    CHECK(IsHyperVVmName("win11-lab_01.local"));
    CHECK(!IsHyperVVmName("") && !IsHyperVVmName("-dash") && !IsHyperVVmName("vm'; Start-Process calc; '") &&
          !IsHyperVVmName("vm`nname") && !IsHyperVVmName("vm$env:PATH") && !IsHyperVVmName(" lead"));

    CHECK(IsAwsInstanceId("i-0abcdef1234567890") && IsAwsInstanceId("mi-0123456789abcdef0"));
    CHECK(!IsAwsInstanceId("i-123") && !IsAwsInstanceId("i-0abcdef12;whoami") &&
          !IsAwsInstanceId("--target") && !IsAwsInstanceId("x-0123456789abcdef"));

    CHECK(IsAzureName("prod-rg_1.east") && !IsAzureName("-rg") && !IsAzureName("rg;rm -rf /"));
    CHECK(IsAzureResourceId("/subscriptions/11111111-2222-3333-4444-555555555555/resourceGroups/prod-rg/providers/Microsoft.Compute/virtualMachines/app-vm-1"));
    CHECK(!IsAzureResourceId("/subscriptions/abc/../etc/passwd") && !IsAzureResourceId("http://evil") &&
          !IsAzureResourceId("/subscriptions/abc;whoami"));

    CHECK(IsGcpName("gce-api-1") && IsGcpName("us-central1-a") && !IsGcpName("-flag") &&
          !IsGcpName("vm --command=evil"));

    // 3. WrapCliCommand wraps .cmd/.bat through cmd.exe /c, leaves .exe direct.
    CHECK(WrapCliCommand("C:\\Tools\\aws.exe", "ssm start-session --target i-01234567") ==
          "\"C:\\Tools\\aws.exe\" ssm start-session --target i-01234567");
    CHECK(WrapCliCommand("C:\\Azure\\az.cmd", "vm list -d --output json") ==
          "cmd.exe /c \"\"C:\\Azure\\az.cmd\" vm list -d --output json\"");

    // 4. Hyper-V parsing: single object (PS ConvertTo-Json quirk), array, integer VMState enum, injection skip.
    {
        const std::string singleObj = R"({"Name":"Ubuntu Dev","State":2,"Id":"1111-2222"})";
        const auto one = ParseHyperVVms(singleObj);
        CHECK(one.size() == 1 && one[0].name == "Ubuntu Dev" && one[0].state == "Running" && one[0].running);

        const std::string arr = R"([
            {"Name":"Win11-Lab","State":"Running","Id":"aaa"},
            {"Name":"StoppedVM","State":3,"Id":"bbb"},
            {"Name":"Evil'; calc; '","State":"Running","Id":"ccc"}
        ])";
        const auto runningOnly = ParseHyperVVms(arr, false);
        CHECK(runningOnly.size() == 1 && runningOnly[0].name == "Win11-Lab");
        const auto allVms = ParseHyperVVms(arr, true);
        CHECK(allVms.size() == 2 && allVms[1].name == "StoppedVM" && !allVms[1].running);

        CloudSettings psMode;
        const auto tPs = MakeHyperVTarget("C:\\Windows\\System32\\WindowsPowerShell\\v1.0\\powershell.exe",
                                          "C:\\Windows\\System32\\vmconnect.exe", one[0], psMode);
        CHECK(tPs.profileId == "hyperv:Ubuntu Dev" && tPs.kind == "vm");
        CHECK(tPs.commandLine.find("Enter-PSSession -VMName 'Ubuntu Dev'") != std::string::npos);

        CloudSettings vmcMode;
        vmcMode.hypervMode = "vmconnect";
        const auto tVmc = MakeHyperVTarget("powershell.exe", "C:\\Windows\\System32\\vmconnect.exe", one[0], vmcMode);
        CHECK(tVmc.commandLine == "\"C:\\Windows\\System32\\vmconnect.exe\" localhost \"Ubuntu Dev\"");
    }

    // 5. AWS SSM parsing & session command building.
    {
        const std::string json = R"({
            "InstanceInformationList": [
                {"InstanceId":"i-0abcdef1234567890","ComputerName":"web-prod-1","PingStatus":"Online","PlatformType":"Linux"},
                {"InstanceId":"mi-0011223344556677","Name":"edge-node","PingStatus":"Online","PlatformType":"Linux"},
                {"InstanceId":"i-1111222233334444","ComputerName":"old-box","PingStatus":"ConnectionLost"},
                {"InstanceId":"i-bad;whoami","ComputerName":"evil","PingStatus":"Online"}
            ]
        })";
        const auto online = ParseAwsSsmInstances(json);
        CHECK(online.size() == 2 && online[0].instanceId == "i-0abcdef1234567890" &&
              online[1].instanceId == "mi-0011223344556677");
        const auto all = ParseAwsSsmInstances(json, true);
        CHECK(all.size() == 3);

        CloudSettings s;
        s.awsProfile = "prod";
        s.awsRegion = "us-west-2";
        const auto target = MakeAwsSsmTarget("C:\\Program Files\\Amazon\\AWSCLIV2\\aws.exe", online[0], s);
        CHECK(target.profileId == "aws:i-0abcdef1234567890" &&
              target.displayName == "web-prod-1 (i-0abcdef1234567890, AWS SSM)");
        CHECK(target.commandLine ==
              "\"C:\\Program Files\\Amazon\\AWSCLIV2\\aws.exe\" ssm start-session --target i-0abcdef1234567890 "
              "--profile prod --region us-west-2");
    }

    // 6. Azure VMs + Bastion auto-matching + fallback to `az ssh vm`.
    {
        const std::string vmJson = R"([
            {
                "name": "app-vm-1",
                "resourceGroup": "prod-rg",
                "location": "eastus",
                "powerState": "VM running",
                "id": "/subscriptions/00000000-0000-0000-0000-000000000001/resourceGroups/prod-rg/providers/Microsoft.Compute/virtualMachines/app-vm-1"
            },
            {
                "name": "stopped-vm",
                "resourceGroup": "prod-rg",
                "powerState": "VM deallocated",
                "id": "/subscriptions/00000000-0000-0000-0000-000000000001/resourceGroups/prod-rg/providers/Microsoft.Compute/virtualMachines/stopped-vm"
            },
            {
                "name": "bad&vm",
                "resourceGroup": "prod-rg",
                "powerState": "VM running",
                "id": "/subscriptions/00000000-0000-0000-0000-000000000001/resourceGroups/prod-rg/providers/Microsoft.Compute/virtualMachines/bad"
            }
        ])";
        const auto vms = ParseAzureVms(vmJson);
        CHECK(vms.size() == 1 && vms[0].name == "app-vm-1" && vms[0].running);

        const std::string bastionJson = R"([
            {"name":"prod-bastion","resourceGroup":"prod-rg","location":"eastus"}
        ])";
        const auto bastions = ParseAzureBastions(bastionJson);
        CHECK(bastions.size() == 1 && bastions[0].name == "prod-bastion");

        CloudSettings s;
        s.azureUser = "ubuntu";
        const auto withBastion = MakeAzureTarget("C:\\Az\\az.cmd", vms[0], bastions, s);
        CHECK(withBastion.displayName == "app-vm-1 (Azure Bastion)");
        CHECK(withBastion.commandLine.find("cmd.exe /c \"\"C:\\Az\\az.cmd\" network bastion ssh --name prod-bastion "
                                           "--resource-group prod-rg --target-resource-id /subscriptions/") == 0);
        CHECK(withBastion.commandLine.find("--auth-type ssh-key --username ubuntu") != std::string::npos);

        const auto withoutBastion = MakeAzureTarget("C:\\Az\\az.cmd", vms[0], {}, s);
        CHECK(withoutBastion.displayName == "app-vm-1 (Azure)");
        CHECK(withoutBastion.commandLine ==
              "cmd.exe /c \"\"C:\\Az\\az.cmd\" ssh vm --resource-group prod-rg --name app-vm-1 --local-user ubuntu\"");
    }

    // 7. GCP IAP parsing (zone URL extraction, RUNNING filter) & session command building.
    {
        const std::string gcpJson = R"([
            {"name":"gce-api-1","zone":"https://www.googleapis.com/compute/v1/projects/my-proj/zones/us-central1-a","status":"RUNNING"},
            {"name":"gce-stopped","zone":"europe-west1-b","status":"TERMINATED"},
            {"name":"bad name","zone":"us-central1-a","status":"RUNNING"}
        ])";
        const auto instances = ParseGcpInstances(gcpJson);
        CHECK(instances.size() == 1 && instances[0].name == "gce-api-1" && instances[0].zone == "us-central1-a");
        CHECK(ExtractGcpZone("https://www.googleapis.com/compute/v1/projects/p/zones/asia-northeast1-c") ==
              "asia-northeast1-c");

        CloudSettings s;
        s.gcpProject = "my-proj";
        const auto target = MakeGcpIapTarget("C:\\CloudSDK\\gcloud.cmd", instances[0], s);
        CHECK(target.profileId == "gcp:us-central1-a/gce-api-1" &&
              target.displayName == "gce-api-1 (us-central1-a, GCP IAP)");
        CHECK(target.commandLine ==
              "cmd.exe /c \"\"C:\\CloudSDK\\gcloud.cmd\" compute ssh gce-api-1 --zone=us-central1-a "
              "--tunnel-through-iap --project=my-proj\"");
    }
}

static void TestDetachAndMerge() {
    Profile prof;
    prof.name = "Command Prompt";
    prof.kind = "local";
    prof.commandLine = "cmd.exe";

    auto makePane = [&](uint64_t id) {
        return std::make_shared<PaneSession>(id, prof, 80, 24, 200, std::vector<Trigger>{}, "");
    };
    auto makeTab = [&](uint64_t id, std::shared_ptr<PaneSession> p, const std::string& title = {}) {
        auto t = std::make_unique<Tab>();
        t->id = id;
        t->title = title;
        t->sessionCategory = prof.kind;
        t->section = SectionNameFor(prof);
        t->root = std::make_unique<SplitNode>();
        t->root->pane = p;
        t->activePane = p.get();
        return t;
    };

    // 1. Detaching a pane from a single-pane tab returns nullptr (caller detaches tab instead).
    auto p1 = makePane(1);
    auto p2 = makePane(2);
    auto p3 = makePane(3);
    auto tab1 = makeTab(10, p1, "Main");
    CHECK(DetachPaneToTab(*tab1, p1.get(), 99) == nullptr);
    CHECK(ExtractPaneNode(tab1->root, p1.get()) == nullptr);

    // 2. Split tab1 into 3 panes, zoom p2, then detach p2 into its own tab.
    CHECK(SplitPaneNode(tab1->root.get(), p1.get(), SplitAxis::Horizontal, p2));
    CHECK(SplitPaneNode(tab1->root.get(), p2.get(), SplitAxis::Vertical, p3));
    tab1->activePane = p2.get();
    tab1->zoomedPane = p2.get();

    auto detachedPaneTab = DetachPaneToTab(*tab1, p2.get(), 11);
    CHECK(detachedPaneTab != nullptr);
    CHECK(detachedPaneTab->id == 11 && detachedPaneTab->root && detachedPaneTab->root->isLeaf() &&
          detachedPaneTab->activePane == p2.get());
    CHECK(tab1->zoomedPane == nullptr);
    CHECK(tab1->activePane == p1.get());
    std::vector<PaneSession*> rem;
    CollectPanes(tab1->root.get(), rem);
    CHECK(rem.size() == 2 && rem[0] == p1.get() && rem[1] == p3.get());

    // 3. SwapPanes swaps p1 and p3 in place.
    CHECK(SwapPanes(tab1->root.get(), p1.get(), p3.get()));
    rem.clear();
    CollectPanes(tab1->root.get(), rem);
    CHECK(rem.size() == 2 && rem[0] == p3.get() && rem[1] == p1.get());
    CHECK(!SwapPanes(tab1->root.get(), p1.get(), p1.get()));
    CHECK(!SwapPanes(tab1->root.get(), p1.get(), p2.get()));  // p2 is not in tab1

    // 4. MergePaneIntoTab merges p2 back into tab1 as a split pane and focuses it.
    std::shared_ptr<PaneSession> p2Back = std::move(detachedPaneTab->root->pane);
    CHECK(MergePaneIntoTab(*tab1, p2Back, SplitAxis::Horizontal));
    CHECK(tab1->activePane == p2.get() && tab1->zoomedPane == nullptr);
    rem.clear();
    CollectPanes(tab1->root.get(), rem);
    CHECK(rem.size() == 3);

    // 5. DetachTabAt, MergeTabInto, MoveTab, and SerializeTab.
    std::vector<std::unique_ptr<Tab>> tabs;
    auto p4 = makePane(4);
    auto p5 = makePane(5);
    tabs.push_back(std::move(tab1));
    tabs.push_back(makeTab(12, p4, "Second"));
    tabs.push_back(makeTab(13, p5, "Third"));
    size_t active = 2;

    // Detaching index 1 shifts active from 2 -> 1.
    auto detachedTab = DetachTabAt(tabs, 1, active);
    CHECK(detachedTab != nullptr && detachedTab->title == "Second");
    CHECK(tabs.size() == 2 && active == 1 && tabs[active]->title == "Third");

    // SerializeTab works directly on a detached Tab.
    Json sj = SerializeTab(*detachedTab);
    CHECK(sj.isObject() && sj["title"].asString() == "Second" && sj["tree"]["type"].asString() == "pane");

    // Merging it back appends and activates it.
    size_t mergedIdx = MergeTabInto(tabs, std::move(detachedTab), active);
    CHECK(mergedIdx == 2 && active == 2 && tabs.size() == 3 && tabs[2]->title == "Second");

    // MoveTab keeps activeTab tracking the same tab ("Second" moves from 2 -> 0).
    CHECK(MoveTab(tabs, 2, 0, active));
    CHECK(active == 0 && tabs[0]->title == "Second" && tabs[1]->title == "Main" && tabs[2]->title == "Third");
    CHECK(!MoveTab(tabs, 0, 0, active) && !MoveTab(tabs, 0, 99, active));

    // Detaching down to empty leaves active == 0 cleanly.
    CHECK(DetachTabAt(tabs, 0, active) != nullptr);
    CHECK(DetachTabAt(tabs, 0, active) != nullptr);
    CHECK(DetachTabAt(tabs, 0, active) != nullptr);
    CHECK(tabs.empty() && active == 0);
    CHECK(DetachTabAt(tabs, 0, active) == nullptr);

    // 6. ReorderSectionNames moves visible sections and refuses hidden/invalid moves.
    std::vector<SessionSection> secs = {
        {"PowerShell", 0, "", {}, false},
        {"Command Prompt", 0, "", {}, false},
        {"WSL", 0, "", {}, false},
        {"HiddenSec", 0, "", {}, true},
    };
    const auto r1 = ReorderSectionNames(secs, 0, 2);
    CHECK((r1 == std::vector<std::string>{"Command Prompt", "WSL", "PowerShell"}));
    const auto r2 = ReorderSectionNames(secs, 2, 0);
    CHECK((r2 == std::vector<std::string>{"WSL", "PowerShell", "Command Prompt"}));
    CHECK(ReorderSectionNames(secs, 1, 1).empty());
    CHECK(ReorderSectionNames(secs, 0, 3).empty());  // hidden target refused
    CHECK(ReorderSectionNames(secs, 3, 0).empty());  // hidden source refused
    CHECK(ReorderSectionNames(secs, 0, 99).empty());
}

// More sections than F keys: F1 and F12 scroll one at a time, except at the far left and right, where they are tabs.
static void TestBarScroll() {
    using namespace tn;
    // A submenu: all its rows, or as many as fit less the two that say how many more there are.
    const auto rows = [](int scroll, int items, int fit, int selected) {
        const MenuView v = MenuShown(scroll, items, fit, selected);
        CHECK(v.first >= 0 && v.first + v.shown <= items && (items == 0 || (selected >= v.first && selected < v.first + v.shown)));
        return std::vector<int>{v.first, v.shown, v.scrolls};
    };
    CHECK(rows(3, 10, 10, 9) == (std::vector<int>{0, 10, 0}) && rows(0, 0, 10, 0) == (std::vector<int>{0, 0, 0}));
    CHECK(rows(0, 11, 10, 0) == (std::vector<int>{0, 8, 1}) && rows(0, 11, 10, 10) == (std::vector<int>{3, 8, 1}));
    CHECK(rows(20, 50, 10, 22) == (std::vector<int>{20, 8, 1}) && rows(20, 50, 10, 5) == (std::vector<int>{5, 8, 1}));
    CHECK(rows(99, 50, 10, 49) == (std::vector<int>{42, 8, 1}) && rows(-5, 50, 10, 0) == (std::vector<int>{0, 8, 1}));
    CHECK(rows(0, 5, -3, 4) == (std::vector<int>{4, 1, 1}) && rows(0, 5, 2, 3) == (std::vector<int>{3, 1, 1}));
    CHECK(!BarScrolls(12) && BarScrolls(13));
    // Up to 12, every key opens its section and there's nothing to scroll.
    CHECK(ClampBarScroll(5, 12) == 0);
    for (size_t k = 0; k < 12; ++k) {
        const BarKey a = BarKeyAction(k, 12, 3);
        CHECK(a.scroll == 0 && a.section == k);
    }
    // 15 sections: scroll runs from 0 to 4.
    CHECK(ClampBarScroll(9, 15) == 4);
    // Far left: F1..F11 are the first 11 sections, F12 scrolls right.
    BarView v = BarShown(0, 15);
    CHECK(v.first == 0 && v.last == 11 && !v.left && v.right);
    for (size_t k = 0; k < 11; ++k) CHECK(BarKeyAction(k, 15, 0).scroll == 0 && BarKeyAction(k, 15, 0).section == k);
    CHECK(BarKeyAction(11, 15, 0).scroll == 1);
    // In the middle: F1 and F12 scroll, F2..F11 are 10 sections.
    v = BarShown(2, 15);
    CHECK(v.first == 2 && v.last == 12 && v.left && v.right);
    CHECK(BarKeyAction(0, 15, 2).scroll == -1);
    CHECK(BarKeyAction(11, 15, 2).scroll == 1);
    BarKey f2 = BarKeyAction(1, 15, 2), f11 = BarKeyAction(10, 15, 2);
    CHECK(f2.scroll == 0 && f2.section == 2);
    CHECK(f11.scroll == 0 && f11.section == 11);
    // Far right: F1 scrolls left, F2..F12 are the last 11 sections.
    v = BarShown(99, 15);
    CHECK(v.first == 4 && v.last == 15 && v.left && !v.right);
    CHECK(BarKeyAction(0, 15, 99).scroll == -1);
    CHECK(BarKeyAction(1, 15, 99).section == 4);
    CHECK(BarKeyAction(11, 15, 99).scroll == 0 && BarKeyAction(11, 15, 99).section == 14);
    // 13 sections: the far left and far right are next to each other's view.
    CHECK(BarShown(0, 13).last == 11 && BarShown(2, 13).first == 2 && BarShown(2, 13).last == 13);
    // Each step right brings one more section into view; leaving the far left skips one, for the left arrow.
    CHECK(BarScrollStep(0, 15, 1) == 2);
    CHECK(BarScrollStep(2, 15, 1) == 3);
    CHECK(BarScrollStep(4, 15, 1) == 4);
    CHECK(BarScrollStep(4, 15, -1) == 3);
    CHECK(BarScrollStep(1, 15, -1) == 0);
    CHECK(BarScrollStep(0, 15, -1) == 0);
    CHECK(BarScrollStep(0, 13, 1) == 2);
    for (size_t count = 13; count < 30; ++count) {
        for (size_t s = 0; s <= ClampBarScroll(99, count); ++s) {
            const BarView here = BarShown(s, count);
            if (here.right) CHECK(BarShown(BarScrollStep(s, count, 1), count).last == here.last + 1 ||
                                  BarShown(BarScrollStep(s, count, 1), count).last == count);
            if (here.left) CHECK(BarShown(BarScrollStep(s, count, -1), count).first == here.first - 1);
            // Every key does something, and every section shown has a key.
            size_t sections = 0;
            for (size_t k = 0; k < 12; ++k) {
                const BarKey key = BarKeyAction(k, count, s);
                CHECK(key.scroll != 0 || (key.section >= here.first && key.section < here.last));
                if (key.scroll == 0) ++sections;
            }
            CHECK(sections == here.last - here.first);
        }
    }
    // Bringing a section into view moves as little as it can.
    CHECK(BarScrollShowing(2, 15, 5) == 2);
    CHECK(BarScrollShowing(2, 15, 0) == 0);
    CHECK(BarScrollShowing(2, 15, 13) == 4);
    CHECK(BarScrollShowing(0, 15, 14) == 4);
    CHECK(BarScrollShowing(0, 15, 10) == 0);
    CHECK(BarScrollShowing(0, 15, 11) == 2);
    CHECK(BarScrollShowing(3, 12, 11) == 0);
}

#ifdef _WIN32
static DWORD ThreadsOfThisProcess() {
    DWORD n = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 te{sizeof(te)};
    for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te))
        if (te.th32OwnerProcessID == GetCurrentProcessId()) ++n;
    CloseHandle(snap);
    return n;
}

static DWORD HandlesOfThisProcess() {
    DWORD n = 0;
    GetProcessHandleCount(GetCurrentProcess(), &n);
    return n;
}
#endif

// Real shells in pseudoconsoles, flooding output, ended every way a pane can end while output is still arriving: the
// pane terminated with output queued, destroyed without being terminated, terminated at once after starting, and the
// shell exiting by itself. Afterwards, the handles and threads must be back where they were (a pipe, process or reader
// thread kept would show), and, built with AddressSanitizer, a reader thread touching a pane already freed would stop
// the program.
static void TestSessionLifetimes() {
#ifdef _WIN32
    Profile p;
    p.name = "Flood";
    p.kind = "local";
    p.commandLine = "cmd.exe /d /c \"for /L %i in (1,1,200000) do @echo line %i of the flood\"";
    p.shellIntegration = false;
    Profile shortFlood = p;
    shortFlood.commandLine = "cmd.exe /d /c \"for /L %i in (1,1,3000) do @echo line %i of a short flood\"";
    auto round = [&](int i) {
        auto pane = std::make_unique<PaneSession>(500 + i, i % 4 == 3 ? shortFlood : p, 80, 24, 200,
                                                  std::vector<Trigger>{}, "");
        std::string error;
        CHECK(pane->Start(nullptr, &error));
        switch (i % 4) {
            case 0:  // terminated while output is still queued
                for (int k = 0; k < i % 7; ++k) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(10));
                    pane->DrainOutput(true, nullptr, 64 * 1024);
                }
                pane->Terminate();
                break;
            case 1:  // destroyed without being terminated: the destructor must end it
                std::this_thread::sleep_for(std::chrono::milliseconds(i % 5 * 5));
                break;
            case 2:  // terminated at once
                pane->Terminate();
                break;
            default: {  // a short flood that ends by itself, drained to the end
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
                while (!pane->hasExited() && std::chrono::steady_clock::now() < deadline) {
                    pane->DrainOutput(true);
                    pane->Resize(40 + i % 50, 10 + i % 20);
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                }
                pane->DrainOutput(true);
                pane->Terminate();
                break;
            }
        }
        pane.reset();
    };
    round(3);  // the pseudoconsole's DLL and its threads, set up once for good
    round(2);
    const DWORD handlesBefore = HandlesOfThisProcess(), threadsBefore = ThreadsOfThisProcess();
    for (int i = 0; i < 30; ++i) round(i);
    DWORD handles = HandlesOfThisProcess(), threads = ThreadsOfThisProcess();
    for (int k = 0; k < 150 && (threads > threadsBefore || handles > handlesBefore + 8); ++k) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        handles = HandlesOfThisProcess();
        threads = ThreadsOfThisProcess();
    }
    if (handles > handlesBefore + 8 || threads > threadsBefore)
        std::printf("  sessions: handles %lu -> %lu, threads %lu -> %lu after 30 opened and closed\n", handlesBefore,
                    handles, threadsBefore, threads);
    CHECK(handles <= handlesBefore + 8);  // slack for what Windows opens on its own time
    CHECK(threads <= threadsBefore);
#endif
}

// A tunnel really started: ssh must run (with only its own handles passed on) and report what went wrong itself,
// here a refused connection to a port nothing listens on, rather than Termi-nous failing to start it.
static void TestTunnelLaunch() {
#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return;
    auto freePort = [] {
        SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        bind(s, reinterpret_cast<sockaddr*>(&a), sizeof(a));
        int len = sizeof(a);
        getsockname(s, reinterpret_cast<sockaddr*>(&a), &len);
        closesocket(s);
        return static_cast<int>(ntohs(a.sin_port));
    };
    Host host;
    host.name = "Closed port";
    host.host = "127.0.0.1";
    host.port = freePort();
    Tunnel tunnel;
    tunnel.name = "Launch test";
    tunnel.host = host.name;
    tunnel.listenPort = freePort();
    tunnel.targetPort = 80;
    {
        TunnelManager manager([] {});
        manager.Configure({tunnel}, {host});
        CHECK(manager.size() == 1);
        manager.Start(0);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        while (manager.state(0) == TunnelState::Connecting && std::chrono::steady_clock::now() < deadline) {
            (void)manager.Poll();
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        const std::string message = manager.message(0);
        if (message.find("Couldn't start ssh") != std::string::npos || message.empty())
            std::printf("  tunnel: %s, \"%s\"\n", TunnelStateName(manager.state(0)), message.c_str());
        CHECK(message.find("Couldn't start ssh") == std::string::npos);
        CHECK(manager.state(0) == TunnelState::Retrying || manager.state(0) == TunnelState::Failed);
        CHECK(!message.empty());  // what ssh said: the connection was refused
        manager.StopAll();
    }
    WSACleanup();
#endif
}

static void TestTimezones() {
    // Typed in an editor: real names only. Loading takes any that look like one.
    for (const char* tz : {"", "local", "UTC+09:30", "America/New_York", "america/new_york", "America/Boise", "US/Eastern", "Etc/GMT+5"})
        CHECK(TypedTimezoneError(tz).empty());
#ifdef _WIN32
    CHECK(TypedTimezoneError("AUS Central Standard Time").empty());
    CHECK(!TypedTimezoneError("Nowhere/Atall").empty() && !TypedTimezoneError("Etc/Unknown").empty());
#endif
    CHECK(!TypedTimezoneError("Not a timezone!").empty());
    CHECK(ValidateTimezone("Nowhere/Atall"));
    // Validation: empty, local/system, UTC/GMT, fixed offsets, IANA names, and rejecting unsafe characters/ranges.
    CHECK(ValidateTimezone(""));
    CHECK(ValidateTimezone("local"));
    CHECK(ValidateTimezone("system"));
    CHECK(ValidateTimezone("UTC"));
    CHECK(ValidateTimezone("GMT"));
    CHECK(ValidateTimezone("Z"));
    CHECK(ValidateTimezone("UTC+09:30"));
    CHECK(ValidateTimezone("UTC-5"));
    CHECK(ValidateTimezone("+05:30"));
    CHECK(ValidateTimezone("-04:00"));
    CHECK(ValidateTimezone("America/New_York"));
    CHECK(ValidateTimezone("Australia/Adelaide"));
    CHECK(ValidateTimezone("Europe/London"));
    CHECK(!ValidateTimezone("UTC+15:00"));
    CHECK(!ValidateTimezone("UTC+09:60"));
    CHECK(!ValidateTimezone("America/New_York;id"));
    CHECK(!ValidateTimezone("UTC\" && calc"));
    CHECK(!ValidateTimezone("../etc/passwd"));
    CHECK(!ValidateTimezone(std::string(80, 'A')));

    // Fixed offset parsing.
    int mins = 0;
    CHECK(ParseFixedOffsetMinutes("UTC", mins) && mins == 0);
    CHECK(ParseFixedOffsetMinutes("UTC+09:30", mins) && mins == 570);
    CHECK(ParseFixedOffsetMinutes("-05:00", mins) && mins == -300);
    CHECK(ParseFixedOffsetMinutes("GMT+2", mins) && mins == 120);
    CHECK(!ParseFixedOffsetMinutes("America/New_York", mins));

    // Effective timezone inheritance & explicit local override.
    CHECK(EffectiveTimezone("", "") == "");
    CHECK(EffectiveTimezone("", "UTC") == "UTC");
    CHECK(EffectiveTimezone("Europe/Berlin", "UTC") == "Europe/Berlin");
    CHECK(EffectiveTimezone("local", "UTC") == "local");
    CHECK(EffectiveTimezone("system", "America/New_York") == "local");

    // Deterministic timestamp formatting: 2024-01-02 00:00:00 UTC (winter) & 2024-07-02 00:00:00 UTC (summer).
    const int64_t winterUtc = 1704153600;
    const int64_t summerUtc = 1719878400;
    std::string formatted;
    CHECK(FormatUnixTimeInTimezone(winterUtc, "UTC", formatted, true) && formatted == "2024-01-02 00:00");
    CHECK(FormatUnixTimeInTimezone(winterUtc, "UTC+09:30", formatted, true) && formatted == "2024-01-02 09:30");
    CHECK(FormatUnixTimeInTimezone(winterUtc, "America/New_York", formatted, true) && formatted == "2024-01-01 19:00");
#ifdef _WIN32
    // Windows registry DST rules put New York at UTC-4 in July.
    CHECK(FormatUnixTimeInTimezone(summerUtc, "America/New_York", formatted, true) && formatted == "2024-07-01 20:00");
#endif
    CHECK(FormatTimezoneClockBadge(winterUtc, "UTC") == "00:00 UTC");
    CHECK(FormatTimezoneClockBadge(winterUtc, "UTC+9:30") == "09:30 UTC+09:30");
    CHECK(FormatTimezoneClockBadge(winterUtc, "America/New_York") == "19:00 America/New_York");

    // The hosts' lists: UTC first, then every Windows time zone's IANA names in order, each one that resolves.
    const std::vector<std::string>& listed = CommonTimezones();
    CHECK(listed.size() > 200 && listed.front() == "UTC");
    CHECK(std::is_sorted(listed.begin() + 1, listed.end()));
    CHECK(std::adjacent_find(listed.begin(), listed.end()) == listed.end());
    for (const char* wanted : {"Australia/Darwin", "Australia/Adelaide", "Australia/Eucla", "Australia/Lord_Howe",
                               "Asia/Kathmandu", "Asia/Tehran", "Pacific/Chatham", "America/St_Johns", "Europe/Kyiv"})
        CHECK(std::find(listed.begin(), listed.end(), wanted) != listed.end());
    // Older names are read but not offered beside the new ones.
    for (const char* old : {"Europe/Kiev", "Asia/Calcutta", "Europe/Frankfurt", "Asia/Mumbai", "Etc/UTC"}) {
        CHECK(std::find(listed.begin(), listed.end(), old) == listed.end());
        CHECK(ValidateTimezone(old));
    }
    for (const std::string& tz : listed) {
        std::string at;
        CHECK(ValidateTimezone(tz) && FormatUnixTimeInTimezone(winterUtc, tz, at, false) && at.size() == 5);
    }
    // Zones at a quarter or half hour, and the far ends of the day.
    CHECK(FormatTimezoneClockBadge(winterUtc, "Australia/Darwin") == "09:30 Australia/Darwin");
    CHECK(FormatTimezoneClockBadge(winterUtc, "Australia/Eucla") == "08:45 Australia/Eucla");
    CHECK(FormatTimezoneClockBadge(winterUtc, "Asia/Kathmandu") == "05:45 Asia/Kathmandu");
    CHECK(FormatTimezoneClockBadge(winterUtc, "Pacific/Kiritimati") == "14:00 Pacific/Kiritimati");
    CHECK(FormatUnixTimeInTimezone(winterUtc, "Pacific/Pago_Pago", formatted, true) && formatted == "2024-01-01 13:00");
#ifdef _WIN32
    // Darwin keeps no daylight saving; Adelaide, Lord Howe (half an hour) and the Chatham Islands do, in January.
    CHECK(FormatUnixTimeInTimezone(summerUtc, "Australia/Darwin", formatted, false) && formatted == "09:30");
    CHECK(FormatUnixTimeInTimezone(winterUtc, "Australia/Adelaide", formatted, false) && formatted == "10:30");
    CHECK(FormatUnixTimeInTimezone(summerUtc, "Australia/Adelaide", formatted, false) && formatted == "09:30");
    CHECK(FormatUnixTimeInTimezone(winterUtc, "Australia/Lord_Howe", formatted, false) && formatted == "11:00");
    CHECK(FormatUnixTimeInTimezone(summerUtc, "Australia/Lord_Howe", formatted, false) && formatted == "10:30");
    CHECK(FormatUnixTimeInTimezone(winterUtc, "Pacific/Chatham", formatted, false) && formatted == "13:45");
#endif

    // POSIX TZ sign inversion & safety.
    CHECK(PosixTzValue("UTC") == "UTC0");
    CHECK(PosixTzValue("UTC+09:30") == "UTC-9:30");
    CHECK(PosixTzValue("UTC-05:00") == "UTC+5");
    CHECK(PosixTzValue("America/New_York") == "America/New_York");
    CHECK(PosixTzValue("local").empty());
    CHECK(PosixTzValue("bad;cmd").empty());

    // Cloud region timezone hints & remote kind detection.
    CHECK(TimezoneForCloudRegion("us-east-1") == "America/New_York");
    CHECK(TimezoneForCloudRegion("ap-southeast-2") == "Australia/Sydney");
    CHECK(TimezoneForCloudRegion("australiaeast") == "Australia/Sydney");
    CHECK(TimezoneForCloudRegion("us-central1-a") == "America/Chicago");
    CHECK(TimezoneForCloudRegion("europe-west2-b") == "Europe/London");
    CHECK(TimezoneForCloudRegion("unknown-region-9").empty());

    CHECK(IsRemoteKind("ssh") && IsRemoteKind("rdp") && IsRemoteKind("vnc") && IsRemoteKind("ftp") &&
          IsRemoteKind("telnet") && IsRemoteKind("cloud") && IsRemoteKind("vm"));
    CHECK(!IsRemoteKind("serial") && !IsRemoteKind("local") && !IsRemoteKind("wsl") && !IsRemoteKind("diff"));
}

static void TestProductionAndRemoteTimezones() {
    // Core Settings: per-profile production & timezone.
    {
        Json root;
        CHECK(Json::Parse(
            R"({"profiles":[{"name":"Prod Shell","kind":"ssh","commandline":"ssh prod","production":true,"timezone":"Europe/London"}]})",
            root));
        Settings s = ParseSettings(root);
        CHECK(s.warnings.empty());
        const Profile* p = s.FindProfile("Prod Shell");
        CHECK(p && p->production && p->timezone == "Europe/London");
    }
    {
        Json bad;
        CHECK(Json::Parse(R"({"profiles":[{"name":"Bad TZ","kind":"ssh","commandline":"ssh x","timezone":"bad;tz"}]})", bad));
        Settings s = ParseSettings(bad);
        const Profile* p = s.FindProfile("Bad TZ");
        CHECK(p && p->timezone.empty());
    }

    // SSH Host production & timezone (including -o SendEnv=TZ only when timezone is set).
    {
        Host h;
        h.name = "prod-web";
        h.host = "web.example.com";
        h.port = 22;
        h.user = "ops";
        h.production = true;
        h.timezone = "America/New_York";
        CHECK(ValidateHost(h).empty());
        const std::string cmd = HostCommandLine(h);
        CHECK(cmd.find("-o SendEnv=TZ") != std::string::npos);
        Json arr = Json::MakeArray();
        arr.push(HostToJson(h));
        std::vector<std::string> warnings;
        SshSettings loaded = LoadSshSettings(arr, Json::MakeArray(), &warnings);
        CHECK(warnings.empty() && loaded.hosts.size() == 1 && loaded.hosts[0] == h);

        Host bad = h;
        bad.timezone = "UTC;rm -rf /";
        CHECK(!ValidateHost(bad).empty());
    }

    // FTP Site production & timezone.
    {
        ftp::Site s;
        s.name = "Prod FTP";
        s.host = "ftp.prod.example";
        s.production = true;
        s.timezone = "UTC";
        ftp::Site round;
        CHECK(ftp::SiteFromJson(ftp::SiteToJson(s), round) && round == s);
    }

    // RDP Host production & timezone.
    {
        RdpHost h;
        h.name = "Prod DC";
        h.host = "dc01.prod.example";
        h.production = true;
        h.timezone = "Australia/Sydney";
        CHECK(ValidateRdpHost(h).empty());
        Json arr = Json::MakeArray();
        arr.push(RdpHostToJson(h));
        std::vector<std::string> warnings;
        auto loaded = LoadRdpHosts(arr, &warnings);
        CHECK(warnings.empty() && loaded.size() == 1 && loaded[0] == h);
    }

    // VNC Host production & timezone.
    {
        VncHost h;
        h.name = "Prod KVM";
        h.host = "kvm.prod.example";
        h.production = true;
        h.timezone = "Europe/Berlin";
        CHECK(ValidateVncHost(h).empty());
        Json arr = Json::MakeArray();
        arr.push(VncHostToJson(h));
        std::vector<std::string> warnings;
        auto loaded = LoadVncHosts(arr, &warnings);
        CHECK(warnings.empty() && loaded.size() == 1 && loaded[0] == h);
    }

    // Telnet Host production & timezone.
    {
        TelnetHost h;
        h.name = "Core Switch";
        h.host = "10.0.0.1";
        h.production = true;
        h.timezone = "UTC+10:00";
        CHECK(ValidateTelnetHost(h).empty());
        Json arr = Json::MakeArray();
        arr.push(TelnetHostToJson(h));
        std::vector<std::string> warnings;
        auto loaded = LoadTelnetHosts(arr, Json::MakeArray(), &warnings, nullptr);
        CHECK(warnings.empty() && loaded.size() == 1 && loaded[0] == h);
    }

    // Password manager credential creation helpers & Windows Credential Manager generic save round-trip.
    {
        const std::string opJson = vault::BuildOnePasswordCreateJson("Prod SSH", "ops", "s3cr3t!");
        Json opParsed;
        CHECK(Json::Parse(opJson, opParsed) && opParsed["title"].asString() == "Prod SSH" &&
              opParsed["category"].asString() == "LOGIN" && opParsed["fields"].size() == 2);

        const std::string bwJson = vault::BuildBitwardenCreateJson("Home Assistant", "admin", "tok_123");
        Json bwParsed;
        CHECK(Json::Parse(bwJson, bwParsed) && bwParsed["name"].asString() == "Home Assistant" &&
              bwParsed["login"]["password"].asString() == "tok_123");

        CHECK(vault::ParseCreatedItemId(R"({"id":"abc123xyz"})") == "abc123xyz");
        CHECK(vault::ParseCreatedItemId(R"({"id":"-bad"})").empty());
        CHECK(vault::ParseKeeperCreatedUid("Record created\nAbCdEfGhIjKlMnOpQrStUv\n") == "AbCdEfGhIjKlMnOpQrStUv");
        // Saving: the password goes on Commander's input in batch mode, never on its command line; quoted as
        // Commander splits a line (POSIX): spaces, quotes of both kinds and backslashes kept as they are.
        CHECK(vault::KeeperArguments("--batch-mode", "C:\\my k\\config.json") == "--config \"C:\\my k\\config.json\" --batch-mode");
        CHECK(vault::KeeperRecordAddLine("Prod DB", "admin", "p w'\"\\x") ==
              "record-add --record-type=login --title='Prod DB' 'login=admin' 'password=p w'\"'\"'\"\\x'\n");
        CHECK(vault::KeeperRecordAddLine("T", "", "s") == "record-add --record-type=login --title='T' 'password=s'\n");
        CHECK(vault::ParseKeeperCreatedUid(R"({"record_uid":"AbCdEfGhIjKlMnOpQrStUv"})") == "AbCdEfGhIjKlMnOpQrStUv");
        CHECK(vault::SanitizeKeePassEntryPath("/Servers/Prod Web/") == "Servers/Prod Web");
        CHECK(vault::SanitizeKeePassEntryPath("../escape").empty());
        CHECK(vault::SanitizeKeePassEntryPath("a|b").empty());

#ifdef _WIN32
        const std::string testTarget = "TermiNousUnitTestCred_012";
        std::string err, readBack;
        CHECK(SetGenericCredential(testTarget, "testuser", "TestPass#42", &err) && err.empty());
        CHECK(ReadCredentialRef("cred:" + testTarget, readBack) && readBack == "TestPass#42");
        WipeString(readBack);
        CHECK(DeleteGenericCredential(testTarget, &err));
        CHECK(!SetGenericCredential("Termi-nous Reserved", "u", "p", &err));
#endif
    }

    // Connection Book preserves production and timezone fields across export/merge.
    {
        Json settings = Json::MakeObject();
        Host h;
        h.name = "prod-db";
        h.host = "db.prod.example";
        h.production = true;
        h.timezone = "UTC";
        Json hosts = Json::MakeArray();
        hosts.push(HostToJson(h));
        settings.set("hosts", hosts);
        Json book = BuildConnectionBook(settings, "Ops");
        ConnectionBookSummary summary;
        auto changes = MergeConnectionBook(Json::MakeObject(), book, false, summary);
        CHECK(summary.added == 1 && changes.size() == 1 && changes[0].first == "hostLookup");
        CHECK(changes[0].second.at(0)["production"].asBool(false) &&
              changes[0].second.at(0)["timezone"].asString() == "UTC");
    }
}

static void TestCloudProfilesAndProduction() {
    using namespace tn::cloud;
    {
        // A saved Azure host is only the machine found when the resource groups agree (where both name one).
        CloudHost h;
        h.provider = Provider::Azure;
        h.target = "web1";
        h.resourceGroup = "rg-prod";
        CloudTarget t;
        t.provider = Provider::Azure;
        t.targetId = "WEB1";
        t.resourceGroup = "RG-PROD";
        CHECK(MatchesHost(h, t));
        t.resourceGroup = "rg-test";
        CHECK(!MatchesHost(h, t));
        t.resourceGroup.clear();
        CHECK(MatchesHost(h, t));
        t.provider = Provider::AwsSsm;
        CHECK(!MatchesHost(h, t));
        CloudSettings off;
        off.azure = false;
        CHECK(!ProviderEnabled(off, Provider::Azure) && ProviderEnabled(off, Provider::GcpIap));
    }
    Json raw;
    CHECK(Json::Parse(R"({
        "hyperv": true, "awsSsm": true, "azure": true, "gcp": true,
        "scopes": [
            {"provider": "aws", "profile": "prod-admin", "region": "ap-southeast-2", "production": true, "timezone": "Australia/Sydney"},
            {"provider": "azure", "profile": "sub-prod-01", "region": "australiaeast", "production": true},
            {"provider": "gcp", "profile": "my-prod-proj", "region": "us-central1", "production": true, "timezone": "America/Chicago"},
            {"provider": "aws", "profile": "bad;profile", "region": "us-east-1"}
        ],
        "hosts": [
            {"name": "payments-api", "provider": "aws", "target": "i-0123456789abcdef0", "profile": "prod-admin", "region": "us-east-1", "production": true, "timezone": "America/New_York"},
            {"name": "az-prod-01", "provider": "azure", "target": "vm-prod-01", "resourceGroup": "rg-prod", "profile": "sub-prod-01", "region": "eastus", "user": "ops", "production": true},
            {"name": "gcp-api", "provider": "gcp", "target": "api-1", "profile": "my-prod-proj", "region": "us-central1-a", "production": true, "timezone": "America/Chicago"},
            {"name": "hv-prod", "provider": "hyperv", "target": "SQL-PROD", "production": true, "timezone": "UTC"}
        ]
    })", raw));

    CloudSettings cs = ParseCloudSettings(raw);
    CHECK(cs.scopes.size() == 3);  // bad;profile skipped
    CHECK(cs.hosts.size() == 4);
    CHECK(cs.scopes[0].profile == "prod-admin" && cs.scopes[0].region == "ap-southeast-2" && cs.scopes[0].production &&
          cs.scopes[0].timezone == "Australia/Sydney");

    // Round-trip through CloudSettingsToJson.
    CloudSettings round = ParseCloudSettings(CloudSettingsToJson(cs));
    CHECK(round == cs);

    // Saved targets generate proper profile/region CLI flags and preserve production + timezone.
    CloudTarget awsSaved = MakeSavedCloudTarget("powershell.exe", "vmconnect.exe", "aws.exe", "az.cmd", "gcloud.cmd",
                                                cs.hosts[0], cs);
    CHECK(awsSaved.production && awsSaved.timezone == "America/New_York");
    CHECK(awsSaved.commandLine.find("--profile prod-admin") != std::string::npos);
    CHECK(awsSaved.commandLine.find("--region us-east-1") != std::string::npos);
    CHECK(awsSaved.displayName.find("prod-admin/us-east-1") != std::string::npos);

    CloudTarget azSaved = MakeSavedCloudTarget("powershell.exe", "vmconnect.exe", "aws.exe", "az.cmd", "gcloud.cmd",
                                               cs.hosts[1], cs);
    CHECK(azSaved.production && azSaved.commandLine.find("--subscription sub-prod-01") != std::string::npos);
    CHECK(azSaved.commandLine.find("--resource-group rg-prod") != std::string::npos);

    CloudTarget gcpSaved = MakeSavedCloudTarget("powershell.exe", "vmconnect.exe", "aws.exe", "az.cmd", "gcloud.cmd",
                                                cs.hosts[2], cs);
    CHECK(gcpSaved.production && gcpSaved.timezone == "America/Chicago");
    CHECK(gcpSaved.commandLine.find("--project=my-prod-proj") != std::string::npos);
    CHECK(gcpSaved.commandLine.find("--zone=us-central1-a") != std::string::npos);

    // ApplyCloudMarkings propagates scope production/timezone and saved host overrides to discovered instances.
    AwsSsmInstance inst{"i-0123456789abcdef0", "ip-10-0-0-5", "web-node", "Online", "Linux", "10.0.0.5", true};
    CloudSettings eff = ScopedSettings(cs, cs.scopes[0]);
    CloudTarget disc = MakeAwsSsmTarget("aws.exe", inst, eff, true);
    CHECK(disc.profile == "prod-admin" && disc.region == "ap-southeast-2");
    CHECK(!ApplyCloudMarkings(disc, cs, &cs.scopes[0]));  // region differs from saved us-east-1, so scope matches only
    CHECK(disc.production && disc.timezone == "Australia/Sydney");

    // Matching saved host on same region marks matchedSaved=true and applies saved host's timezone & name.
    CloudSettings effUs = cs;
    effUs.awsProfile = "prod-admin";
    effUs.awsRegion = "us-east-1";
    CloudTarget discUs = MakeAwsSsmTarget("aws.exe", inst, effUs, true);
    CHECK(ApplyCloudMarkings(discUs, cs, nullptr));
    CHECK(discUs.production && discUs.timezone == "America/New_York");
    CHECK(discUs.sessionName.find("payments-api") != std::string::npos);

    // Legacy single-scope display name stays unchanged when tagScopeInLabel=false.
    CloudTarget legacy = MakeAwsSsmTarget("aws.exe", inst, effUs, false);
    CHECK(legacy.displayName == "web-node (i-0123456789abcdef0, AWS SSM)");
}

static void TestRcon() {
    using namespace tn::rcon;

    // Packet encode & single/chunked/multi-packet decode.
    const std::string p1 = EncodePacket(7, kAuth, "s3cr3t");
    const std::string p2 = EncodePacket(8, kExecCommand, "list");
    const std::string p3 = EncodePacket(8, kResponseValue, "There are 2/20 players online");
    const std::string stream = p1 + p2 + p3;

    PacketDecoder dec;
    std::vector<Packet> packets;
    for (size_t i = 0; i < stream.size(); ++i) {
        CHECK(dec.Feed(&stream[i], 1, packets));
    }
    CHECK(!dec.failed() && packets.size() == 3);
    CHECK(packets[0].id == 7 && packets[0].type == kAuth && packets[0].body == "s3cr3t");
    CHECK(packets[1].id == 8 && packets[1].type == kExecCommand && packets[1].body == "list");
    CHECK(packets[2].id == 8 && packets[2].type == kResponseValue &&
          packets[2].body == "There are 2/20 players online");

    // Reject malformed lengths (< 10 or > kMaxPacketSize).
    {
        PacketDecoder bad;
        std::vector<Packet> out;
        const char tiny[4] = {5, 0, 0, 0};
        CHECK(!bad.Feed(tiny, sizeof(tiny), out) && bad.failed() && !bad.error().empty());
    }
    {
        PacketDecoder huge;
        std::vector<Packet> out;
        const char big[4] = {0, 0, 0x20, 0};  // 2 MiB > 1 MiB cap
        CHECK(!huge.Feed(big, sizeof(big), out) && huge.failed());
    }

    // Minecraft § colour & 24-bit hex codes -> ANSI SGR.
    const std::string colored = TranslateGameColors("\xC2\xA7" "aOnline: \xC2\xA7" "l2\xC2\xA7r");
    CHECK(colored.find("\x1b[92mOnline: ") != std::string::npos);
    CHECK(colored.find("\x1b[1m2\x1b[0m") != std::string::npos);
    const std::string hex = TranslateGameColors("\xC2\xA7x\xC2\xA7" "f\xC2\xA7" "f\xC2\xA7" "0\xC2\xA7" "0\xC2\xA7" "8\xC2\xA7" "0Hi");
    CHECK(hex.find("\x1b[38;2;255;0;128mHi\x1b[0m") != std::string::npos);

    // Defaults, validation, JSON round-trip, and IsRemoteKind.
    CHECK(DefaultPortForGame("minecraft") == 25575);
    CHECK(DefaultPortForGame("source") == 27015);
    CHECK(DefaultPortForGame("factorio") == 27015);
    CHECK(IsRemoteKind("rcon"));

    RconServer srv;
    srv.name = "Survival SMP";
    srv.host = "mc.example.com";
    srv.port = 25575;
    srv.game = "minecraft";
    srv.passwordFrom = "vault:mc_rcon";
    srv.colorCodes = true;
    srv.production = true;
    srv.timezone = "Australia/Sydney";
    CHECK(ValidateRconServer(srv).empty());

    RconServer badSrv = srv;
    badSrv.port = 0;
    CHECK(!ValidateRconServer(badSrv).empty());
    badSrv = srv;
    badSrv.host = "bad host;rm";
    CHECK(!ValidateRconServer(badSrv).empty());
    badSrv = srv;
    badSrv.timezone = "Not/A Real;TZ";
    CHECK(!ValidateRconServer(badSrv).empty());

    Json arr = Json::MakeArray();
    arr.push(RconServerToJson(srv));
    std::vector<std::string> warnings;
    const auto loaded = LoadRconServers(arr, &warnings);
    CHECK(warnings.empty() && loaded.size() == 1 && loaded[0] == srv);
}

static void TestWebConsoles() {
    using namespace tn::wc;

    CHECK(IsRemoteKind("web"));

    UrlParts parts;
    CHECK(ParseUrl("http://homeassistant.local:8123", parts));
    CHECK(!parts.https && parts.host == "homeassistant.local" && parts.port == 8123);
    CHECK(ParseUrl("https://NAS.Example.com/webman/index.cgi?x=1#top", parts));
    CHECK(parts.https && parts.host == "nas.example.com" && parts.port == 443);
    CHECK(ParseUrl("https://[fe80::1]:8006/", parts));
    CHECK(parts.https && parts.host == "fe80::1" && parts.port == 8006);
    CHECK(ParseUrl("https://192.168.1.1?page=status", parts) && parts.host == "192.168.1.1");
    for (const char* badUrl : {"", "javascript:alert(1)", "file:///C:/Windows", "ftp://nas.local",
                               "https://admin:secret@router.lan/", "http://nas.local:99999", "http://nas local/"}) {
        CHECK(!ParseUrl(badUrl, parts));
    }

    WebConsole page;
    page.name = "Proxmox";
    page.url = "  https://pve.lan:8006/#v1:0:18:4  ";
    page.acceptUntrustedCertificate = true;
    page.production = true;
    page.timezone = "Europe/London";
    CHECK(ValidateWebConsole(page).empty());
    CHECK(NormalizeUrl(page.url) == "https://pve.lan:8006/#v1:0:18:4");

    WebConsole bad = page;
    bad.name.clear();
    CHECK(!ValidateWebConsole(bad).empty());
    bad = page;
    bad.url = "http://pve.lan:8006/";  // no certificate to accept over http
    CHECK(!ValidateWebConsole(bad).empty());
    bad.acceptUntrustedCertificate = false;
    CHECK(ValidateWebConsole(bad).empty());
    bad = page;
    bad.timezone = "UTC+15:00";
    CHECK(!ValidateWebConsole(bad).empty());

    // Saved and loaded unchanged; a second page with the same name, or a bad one, is skipped with a warning.
    Json arr = Json::MakeArray();
    arr.push(WebConsoleToJson(page));
    arr.push(WebConsoleToJson(page));
    Json broken = Json::MakeObject();
    broken.set("name", Json("Broken"));
    broken.set("url", Json("ftp://x"));
    arr.push(broken);
    std::vector<std::string> warnings;
    auto loaded = LoadWebConsoles(arr, &warnings);
    page.url = NormalizeUrl(page.url);
    CHECK(loaded.size() == 1 && loaded[0] == page);
    CHECK(warnings.size() == 2);
    CHECK(!WebConsoleToJson(WebConsole{"Router", "https://192.168.1.1"}).has("acceptUntrustedCertificate"));

    // Local network hosts, by name or address.
    for (const char* lan : {"127.0.0.1", "10.0.0.5", "172.16.0.1", "172.31.255.255", "192.168.1.1", "169.254.10.20",
                            "::1", "fd12:3456::1", "fc00::1", "fe80::1", "::ffff:192.168.0.10", "localhost", "nas",
                            "pve.lan", "printer.local", "router.home.arpa", "idrac.internal", "box.localdomain",
                            "app.localhost", "NAS.LAN", "nas.local."}) {
        CHECK(IsLocalNetworkHost(lan));
    }
    for (const char* wan : {"", "8.8.8.8", "172.32.0.1", "172.15.0.1", "192.169.1.1", "11.0.0.1", "2001:db8::1",
                            "fd::1", "::ffff:8.8.8.8", "example.com", "pve.lan.example.com", ".lan", "1.2.3",
                            "256.1.1.1", "lan.evil.com"}) {
        CHECK(!IsLocalNetworkHost(wan));
    }

    // Untrusted certificates: accepted for any https address on the local network, and on a page's own host and port
    // when the page allows it, refused otherwise.
    using CD = CertificateDecision;
    WebConsole plain{"Router", "https://router.example.com/", false, "", false};
    // A page on the internet can't use the local network rule for what it asks for from here.
    CHECK(DecideUntrustedCertificate(plain, "https://192.168.1.1/cgi-bin/luci") == CD::Refuse);
    CHECK(DecideUntrustedCertificate(page, "https://192.168.1.1/cgi-bin/luci") == CD::LocalNetwork);
    CHECK(DecideUntrustedCertificate(page, "https://nas.lan:5001/") == CD::LocalNetwork);
    CHECK(DecideUntrustedCertificate(plain, "https://router.example.com/") == CD::Refuse);
    CHECK(DecideUntrustedCertificate(plain, "http://192.168.1.1/") == CD::Refuse);  // no certificate over http
    CHECK(DecideUntrustedCertificate(plain, "not an address") == CD::Refuse);
    WebConsole allowing{"Remote", "https://console.example.com:8443/ui", false, "", true};
    CHECK(DecideUntrustedCertificate(allowing, "https://console.example.com:8443/api") == CD::AllowedByPage);
    CHECK(DecideUntrustedCertificate(allowing, "https://CONSOLE.example.com:8443/") == CD::AllowedByPage);
    CHECK(DecideUntrustedCertificate(allowing, "https://console.example.com/") == CD::Refuse);  // another port
    CHECK(DecideUntrustedCertificate(allowing, "https://console.example.com.evil.com:8443/") == CD::Refuse);
    CHECK(DecideUntrustedCertificate(allowing, "https://cdn.example.com/lib.js") == CD::Refuse);
    CHECK(DecideUntrustedCertificate(allowing, "https://10.1.2.3/") == CD::Refuse);
    CHECK(DecideUntrustedCertificate(page, "https://pve.lan:8006/") == CD::LocalNetwork);  // local wins: no warning

    // With local network acceptance turned off, only a page's own opt-in is left.
    CHECK(DecideUntrustedCertificate(plain, "https://192.168.1.1/", false) == CD::Refuse);
    CHECK(DecideUntrustedCertificate(plain, "https://nas.lan:5001/", false) == CD::Refuse);
    CHECK(DecideUntrustedCertificate(page, "https://pve.lan:8006/x", false) == CD::AllowedByPage);
    CHECK(DecideUntrustedCertificate(page, "https://other.lan:8006/", false) == CD::Refuse);

    // Favicons are cached by address: 16 hex digits, the same for the same address, another for another.
    const std::string icon = FaviconFileName(page);
    CHECK(icon.size() == 20 && icon.substr(16) == ".png" &&
          icon.find_first_not_of("0123456789abcdef") == 16);
    WebConsole renamed = page;
    renamed.name = "Renamed";
    renamed.url = "  " + page.url + " ";
    CHECK(FaviconFileName(renamed) == icon);
    renamed.url = "https://pve.lan:8007/";
    CHECK(FaviconFileName(renamed) != icon);
}

static void TestPrSshSync() {
    using namespace tn::prsync;

    // Path normalization & traversal rejection.
    CHECK(NormalizeRelativePath("src\\main.cpp") == "src/main.cpp");
    CHECK(NormalizeRelativePath("./a//b/c.txt") == "a/b/c.txt");
    CHECK(NormalizeRelativePath("../escape.txt").empty());
    CHECK(NormalizeRelativePath("a/../../escape.txt").empty());
    CHECK(NormalizeRelativePath("/etc/passwd").empty());
    CHECK(NormalizeRelativePath("C:\\Windows\\win.ini").empty());
    CHECK(NormalizeRelativePath("bad\nfile").empty());

    // PR ref validation.
    CHECK(ValidatePrSource("42").empty());
    CHECK(ValidatePrSource("https://github.com/org/repo/pull/42").empty());
    CHECK(ValidatePrSource("origin/main").empty());
    CHECK(!ValidatePrSource("-oProxyCommand=calc").empty());
    CHECK(!ValidatePrSource("main;rm -rf /").empty());

    // gh pr view --json files parsing.
    std::string err;
    const auto ghFiles = ParseGhPrFilesJson(
        R"({"files":[{"path":"src/a.cpp","additions":5},{"path":"src/b.cpp","status":"added"},{"path":"old.txt","status":"removed"},{"path":"../evil","status":"added"}]})",
        &err);
    CHECK(err.empty() && ghFiles.size() == 3);
    CHECK(ghFiles[0].path == "src/a.cpp" && ghFiles[0].status == PrFileStatus::Modified);
    CHECK(ghFiles[1].path == "src/b.cpp" && ghFiles[1].status == PrFileStatus::Added);
    CHECK(ghFiles[2].path == "old.txt" && ghFiles[2].status == PrFileStatus::Deleted);

    // GitHub REST API /pulls/<n>/files array format.
    const auto restFiles = ParsePrFileList(
        R"([{"filename":"web/app.js","status":"modified"},{"filename":"web/new.css","status":"added"}])", &err);
    CHECK(err.empty() && restFiles.size() == 2 && restFiles[0].path == "web/app.js" &&
          restFiles[1].status == PrFileStatus::Added);

    // git diff --name-status parsing (including rename R100).
    const auto gitFiles = ParsePrFileList("M\tsrc/a.cpp\nA\tsrc/new.h\nD\tremoved.txt\nR100\told.cpp\tsrc/moved.cpp\n");
    CHECK(gitFiles.size() == 4);
    CHECK(gitFiles[2].path == "removed.txt" && gitFiles[2].status == PrFileStatus::Deleted);
    CHECK(gitFiles[3].path == "src/moved.cpp" && gitFiles[3].status == PrFileStatus::Renamed);

    // SHA-256 NIST test vectors.
    CHECK(ComputeSha256Hex("", 0) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(ComputeSha256Hex("abc", 3) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

    // sha256sum output parsing with remote base stripping.
    const std::string h1 = ComputeSha256Hex("hello", 5);
    const std::string h2 = ComputeSha256Hex("world", 5);
    const auto parsedHashes =
        ParseSha256SumOutput(h1 + "  /var/www/app/src/a.cpp\n" + h2 + " */var/www/app/src/same.cpp\n", "/var/www/app");
    CHECK(parsedHashes.size() == 2);
    CHECK(parsedHashes.at("src/a.cpp") == h1);
    CHECK(parsedHashes.at("src/same.cpp") == h2);

    // Remote path joining and parent directory creation order.
    CHECK(JoinRemotePath("/var/www/app/", "src/ui/main.js") == "/var/www/app/src/ui/main.js");
    const auto parents = RemoteParentDirs("/var/www/app", "src/ui/main.js");
    CHECK((parents == std::vector<std::string>{"/var/www/app/src", "/var/www/app/src/ui"}));

    // Diff computation: only NewOnRemote and Changed are selected for upload!
    std::vector<PrFileEntry> pr = {
        {"src/same.cpp", PrFileStatus::Modified},
        {"src/changed.cpp", PrFileStatus::Modified},
        {"src/new.cpp", PrFileStatus::Added},
        {"src/deleted.cpp", PrFileStatus::Deleted},
        {"src/missing_local.cpp", PrFileStatus::Modified},
        {"src/size_changed.txt", PrFileStatus::Modified},
    };
    std::map<std::string, LocalFileInfo> local = {
        {"src/same.cpp", {true, 100, 1000, h1}},
        {"src/changed.cpp", {true, 100, 1000, h1}},
        {"src/new.cpp", {true, 50, 1000, h2}},
        {"src/size_changed.txt", {true, 200, 1000, ""}},
    };
    std::map<std::string, RemoteFileInfo> remote = {
        {"src/same.cpp", {true, 100, 1000, h1}},
        {"src/changed.cpp", {true, 100, 1000, h2}},
        {"src/deleted.cpp", {true, 40, 900, ""}},
        {"src/size_changed.txt", {true, 150, 1000, ""}},
    };
    const auto rows = ComputePrSshDiff(pr, local, remote);
    CHECK(rows.size() == 6);
    CHECK(rows[0].state == SyncState::Unchanged && !rows[0].selected);
    CHECK(rows[1].state == SyncState::Changed && rows[1].selected);
    CHECK(rows[2].state == SyncState::NewOnRemote && rows[2].selected);
    CHECK(rows[3].state == SyncState::DeletedInPr && !rows[3].selected);
    CHECK(rows[4].state == SyncState::MissingLocal && !rows[4].selected);
    CHECK(rows[5].state == SyncState::Changed && rows[5].selected);

    const auto uploads = SelectFilesToUpload(rows);
    CHECK((uploads == std::vector<std::string>{"src/changed.cpp", "src/new.cpp", "src/size_changed.txt"}));
}

// The error log: a line for each thing, without secrets, not the same one over and over, and a new file once it is big.
static void TestErrorLog() {
    const std::filesystem::path log = ErrorLogPath();  // the tests' own: see main
    CHECK(log.filename() == L"tn_core_tests_errors.log");
    std::error_code ec;
    std::filesystem::remove(log, ec);
    const auto read = [&] {
        std::ifstream in(log, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    };
    CHECK(LogError("Saving \"x\"", "the disk\r\nis  full"));
    const std::string first = read();
    CHECK(std::regex_match(first, std::regex(R"(\d{4}-\d\d-\d\dT\d\d:\d\d:\d\dZ \[core_tests\] pid \d+: Saving "x": the disk is full\r\n)")));
    CHECK(!LogError("Saving \"x\"", "the disk\r\nis  full") && read() == first);  // the same again
    CHECK(LogError("Signing in", "--password=hunter2 was refused"));
    CHECK(read().find("hunter2") == std::string::npos && read().find("--password=[REDACTED] was refused") != std::string::npos);

    CHECK(ErrorLogText("a", "") == "a" && ErrorLogText("a", "b") == "a: b");
    CHECK(ErrorLogText("a", std::string(100000, 'z')).size() <= 2003);
    const std::string wide = ErrorLogText("", std::string(1999, ' ') + "\xE2\x82\xAC\xE2\x82\xAC");
    CHECK(DecodeUtf8(wide).find(U'\uFFFD') == std::u32string::npos);  // not cut inside a character

    std::string why;
    CHECK(Guarded("Nothing wrong", [] {}, &why) && why.empty());
    CHECK(!Guarded("Doing this", [] { throw std::runtime_error("it broke"); }, &why) && why == "it broke");
    CHECK(read().find("Doing this: it broke\r\n") != std::string::npos);
    CHECK(!Guarded("Doing that", [] { throw 7; }, &why) && !why.empty());
    CHECK(!Guarded("Doing more", [] { throw std::bad_alloc(); }, &why) && why.find("memory") != std::string::npos);

    // Many threads at once: whole lines, none lost.
    std::vector<std::thread> threads;
    for (int t = 0; t < 8; ++t)
        threads.emplace_back([t] {
            for (int i = 0; i < 20; ++i) LogError("thread", std::to_string(t) + "-" + std::to_string(i) + "-end");
        });
    for (auto& t : threads) t.join();
    const std::string all = read();
    for (int t = 0; t < 8; ++t)
        for (int i = 0; i < 20; ++i)
            CHECK(all.find(": thread: " + std::to_string(t) + "-" + std::to_string(i) + "-end\r\n") != std::string::npos);

    { std::ofstream(log, std::ios::binary | std::ios::app) << std::string(1024 * 1024, '.'); }
    const std::filesystem::path old = log.parent_path() / L"tn_core_tests_errors.old.log";
    std::filesystem::remove(old, ec);
    CHECK(LogError("After", "the big one"));
    CHECK(std::filesystem::exists(old) && read().find("After: the big one") != std::string::npos && read().size() < 200);
    std::filesystem::remove(old, ec);

    // A log that can't be written isn't an error of its own.
    SetEnvironmentVariableW(L"TN_ERROR_LOG", L"Z:\\nowhere\\at all\\errors.log");
    CHECK(!LogError("Nowhere", "to write"));
    SetEnvironmentVariableW(L"TN_ERROR_LOG", log.c_str());
}

// Text that std::regex gives up on, by throwing: it ended Termi-nous when a session with a long unbroken run of
// letters (such as base64) was saved, or given to the assistant.
static void TestLongTextIsSearched() {
    for (const size_t n : {1000u, 20000u, 300000u}) {
        const std::string word(n, 'a');
        int count = 0;
        CHECK(RedactSecrets(word, &count) == word && count == 0);
        const std::string mixed = RedactSecrets(word + "\nDB_PASSWORD=s3cr3t\n" + word, &count);
        CHECK(count == 1 && mixed.find("s3cr3t") == std::string::npos && mixed.find("DB_PASSWORD=[REDACTED]") != std::string::npos);
        // The secret itself being long.
        CHECK(RedactSecrets("password=" + word).find("aaaa") == std::string::npos);
    }
    // The setting's name at the end of a long run.
    CHECK(RedactSecrets(std::string(5000, 'x') + "_password=s3cr3t").find("s3cr3t") == std::string::npos);
}

static void TestTriggerProblems() {
    Trigger slow, good;
    slow.pattern = "(a+)+$";
    good.pattern = "ERROR";
    good.notify = good.hasColor = true;
    Profile p;
    PaneSession pane(1, p, 80, 24, 1000, std::vector<Trigger>{slow, good}, "");
    pane.terminal().Feed("ERROR " + std::string(40, 'a') + "b");
    bool notify = false;
    std::string problem;
    CHECK(pane.EvaluateTriggers(0, &notify, &problem).size() == 1 && notify);  // the other one still works
    CHECK(problem.find("(a+)+$") != std::string::npos && problem.find("too complicated") != std::string::npos);
    problem.clear();
    CHECK(pane.EvaluateTriggers(0, &notify, &problem).size() == 1 && problem.empty());  // said once: it is off now

    Json root;
    std::string error;
    CHECK(Json::Parse(R"({"triggers":[{"pattern":"(unclosed"},{"pattern":"fine"}]})", root, &error));
    const Settings s = ParseSettings(root);
    CHECK(s.triggers.size() == 1 && s.triggers[0].pattern == "fine");
    CHECK(std::any_of(s.warnings.begin(), s.warnings.end(),
                      [](const std::string& w) { return w.find("(unclosed") != std::string::npos; }));
}

Json ParsedJson(const std::string& text) {
    Json j;
    CHECK(Json::Parse(text, j));
    return j;
}

// docs/plugin-api.md names every type, field, function and constant of the plugin interface.
void TestPluginApiReference() {
    const auto read = [](const char* path) {
        std::ifstream in(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), {});
    };
    const std::string header = std::regex_replace(read(TN_SOURCE_DIR "/include/TermiNousPlugin.h"),
                                                  std::regex(R"(/\*[^*]*\*+([^/*][^*]*\*+)*/)"), "");
    const std::string reference = read(TN_SOURCE_DIR "/docs/plugin-api.md");
    std::set<std::string> known;
    const std::regex word(R"(\w+)"), name(R"(\b(T[Nn]_?\w+)|\(\*(\w+)\)|(\w+);)");
    for (std::sregex_iterator it(reference.begin(), reference.end(), word), end; it != end; ++it) known.insert(it->str());
    size_t names = 0;
    for (std::sregex_iterator it(header.begin(), header.end(), name), end; it != end; ++it) {
        const std::string n = (*it)[1].matched ? (*it)[1] : (*it)[2].matched ? (*it)[2] : (*it)[3];
        ++names;
        if (!known.count(n)) std::printf("docs/plugin-api.md doesn't mention %s\n", n.c_str());
        CHECK(known.count(n));
    }
    CHECK(names > 150);
}

// The plugins' HELP.MD: its settings examples are read without a complaint, and the values it calls correct and
// incorrect are taken and refused.
Json HelpExample(const char* plugin, int which = 0) {
    std::ifstream in(std::string(TN_SOURCE_DIR "/plugins/") + plugin + "/HELP.MD", std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const std::string fence = "```json";
    size_t start = text.find(fence);
    while (which-- > 0 && start != std::string::npos) start = text.find(fence, start + 1);
    const size_t end = start == std::string::npos ? start : text.find("```", start + fence.size());
    if (end == std::string::npos) return {};
    return ParsedJson("{" + text.substr(start + fence.size(), end - start - fence.size()) + "}");
}

void TestHelpFiles() {
    using namespace std::string_literals;
    std::vector<std::string> warnings;
    auto read = [](const char* plugin, const char* key) { return HelpExample(plugin)[key]; };
    bool legacy = false;
    CHECK(LoadTelnetHosts(read("telnet", "telnetHosts"), Json(), &warnings, &legacy).size() == 2);
    CHECK(LoadVncHosts(read("vnc", "vncHosts"), &warnings).size() == 2);
    CHECK(LoadRdpHosts(read("rdp", "rdpHosts"), &warnings).size() == 2);
    CHECK(rcon::LoadRconServers(read("rcon", "rconServers"), &warnings).size() == 2);
    CHECK(LoadSerialPresets(HelpExample("serial"), &warnings).size() == 2);
    CHECK(wc::LoadWebConsoles(read("webconsoles", "webConsoles"), &warnings).size() == 2);
    CHECK(ftp::SitesFromJson(read("ftp", "ftpSites")).size() == 1);
    const SshSettings ssh = LoadSshSettings(read("ssh", "hosts"), read("ssh", "tunnels"), &warnings);
    CHECK(ssh.hosts.size() == 1 && ssh.tunnels.size() == 1);
    CHECK(scan::LoadServices(HelpExample("scanner")["portServices"], &warnings).size() == 4 && warnings.empty());
    CHECK(HelpExample("scanner", 1)["scannedPorts"]["192.168.1.20"].size() == 3);
    CHECK(LoadSshSettings(HostsFor(HelpExample("scanner", 2), "ssh"), Json(), &warnings).hosts.at(0).user == "me");
    CHECK(wc::LoadWebConsoles(HostsFor(HelpExample("scanner", 2), "webconsoles"), &warnings).at(0).url == "https://192.168.1.20:5001/");
    const auto cloud = cloud::ParseCloudSettings(read("cloud", "cloud"));
    CHECK(cloud.scopes.size() == 1 && cloud.hosts.size() == 1);
    CHECK(dosbox::ParseGames(read("dosbox", "dosbox")["games"], &warnings).size() == 2);
    for (const std::string& w : warnings) std::printf("help example: %s\n", w.c_str());
    CHECK(warnings.empty());
    for (const char* plugin : {"agents", "assistant", "everything", "gitbash", "python", "tftp", "vault"})
        CHECK(HelpExample(plugin).isObject());

    for (const char* zone : {"", "Europe/London", "America/New_York", "UTC+9", "UTC-05:30", "UTC+09:30", "UTC+10"})
        CHECK(ValidateTimezone(zone));
    for (const char* zone : {"Nowhere/Atall", "London", "eu-west-2"}) CHECK(!TypedTimezoneError(zone).empty());  // as the editors ask

    auto telnet = [](const char* host, int port) { return ValidateTelnetHost({"n", host, port, false, ""}).empty(); };
    CHECK(telnet("10.0.0.2", 23) && telnet("switch.lan", 2323) && telnet("fd00::12", 23));
    CHECK(!telnet("telnet://10.0.0.2", 23) && !telnet("10.0.0.2 23", 23) && !telnet("-switch", 23) && !telnet("", 23));
    CHECK(!telnet("a", 0) && !telnet("a", 70000));

    auto serial = [](const char* json) {
        std::vector<std::string> why;
        return LoadSerialPresets(ParsedJson("{\"serialPorts\":[{\"name\":\"n\","s + json + "}]}"), &why).size() == 1;
    };
    for (const char* ok : {R"("port":"COM3")", R"("baudRate":9600)", R"("dataBits":7)", R"("parity":"mark")",
                           R"("stopBits":"1.5")", R"("flowControl":"rtscts")", R"("newline":"crlf")", R"("lineDelayMs":100)"})
        CHECK(serial(ok));
    for (const char* bad : {R"("port":"COM 3")", R"("port":"\\\\.\\COM3")", R"("port":"3:")", R"("baudRate":0)", R"("dataBits":9)",
                            R"("dataBits":4)", R"("parity":"N")", R"("stopBits":3)", R"("stopBits":0)", R"("flowControl":"hardware")",
                            R"("flowControl":"rts/cts")", R"("newline":"enter")", R"("charDelayMs":-1)", R"("charDelayMs":5000)",
                            R"("lineDelayMs":60000)"})
        CHECK(!serial(bad));

    std::string host;
    int port = 0;
    CHECK(ParseVncAddress("lab", host, port) && port == 5900);
    CHECK(ParseVncAddress("lab:1", host, port) && port == 5901);
    CHECK(ParseVncAddress("lab::5905", host, port) && port == 5905);
    CHECK(ParseVncAddress("[fd00::20]:1", host, port) && port == 5901);
    for (const char* bad : {"vnc://lab", "lab:100", "lab::99999", "[fd00::20"}) CHECK(!ParseVncAddress(bad, host, port));
    CHECK(ParseRdpAddress("10.0.0.20:3390", host, port) && port == 3390);
    CHECK(ParseRdpAddress("[fd00::20]:3390", host, port) && port == 3390);
    for (const char* bad : {"rdp://build01", "\\\\build01", "10.0.0.20:99999", "fd00::20"}) CHECK(!ParseRdpAddress(bad, host, port));
    auto computer = [](const char* name) {
        VncHost vnc;
        RdpHost rdp;
        rcon::RconServer server;
        vnc.name = rdp.name = server.name = "n";
        vnc.host = rdp.host = server.host = name;
        const bool ok = ValidateVncHost(vnc).empty();
        CHECK(ValidateRdpHost(rdp).empty() == ok && rcon::ValidateRconServer(server).empty() == ok);
        return ok;
    };
    CHECK(computer("kiosk.example.com") && computer("[fd00::20]"));
    CHECK(!computer("kiosk:1") && !computer("http://kiosk") && !computer("my kiosk") && !computer("fd00::12"));

    for (const char* ref : {"vault:lab", "cred:lab-vnc", "keepass:C:\\Me.kdbx|Lab/VNC", ""}) CHECK(ValidateCredentialRef(ref).empty());
    for (const char* ref : {"hunter2", "lab-vnc", "web"}) CHECK(!ValidateCredentialRef(ref).empty());

    wc::UrlParts url;
    for (const char* ok : {"https://192.168.1.1", "https://nas.local:5001", "http://pve.lan:8006/", "https://[fe80::1]:8006/"})
        CHECK(wc::ParseUrl(ok, url));
    for (const char* bad : {"192.168.1.1", "ftp://nas.local", "https://fe80::1/", "https://admin:secret@router.lan/",
                            "https://nas.local:99999", "https://my nas/"})
        CHECK(!wc::ParseUrl(bad, url));

    auto sshHost = [](auto change) {
        Host h;
        h.name = h.host = "web";
        change(h);
        return ValidateHost(h).empty();
    };
    CHECK(sshHost([](Host& h) { h.host = "fd00::12"; }) && sshHost([](Host& h) { h.user = "EXAMPLE\\me"; }));
    CHECK(sshHost([](Host& h) { h.jumpHost = "me@bastion.example.com:22"; }) && sshHost([](Host& h) { h.jumpHost = "a.lan,b.lan"; }));
    CHECK(!sshHost([](Host& h) { h.host = "deploy@web.example.com"; }) && !sshHost([](Host& h) { h.host = "ssh://web"; }));
    CHECK(!sshHost([](Host& h) { h.user = "-deploy"; }) && !sshHost([](Host& h) { h.user = "my user"; }));
    CHECK(!sshHost([](Host& h) { h.jumpHost = "a.lan, b.lan"; }));
    CHECK(ValidateSshOption("ServerAliveInterval=30").empty());
    CHECK(!ValidateSshOption("ServerAliveInterval 30").empty() && !ValidateSshOption("ProxyCommand=x").empty());

    auto cloudHost = [](const char* json) {
        return cloud::ParseCloudSettings(ParsedJson("{\"hosts\":[{"s + json + "}]}")).hosts.size() == 1;
    };
    CHECK(cloudHost(R"("provider":"aws","target":"i-0123456789abcdef0","region":"eu-west-2")"));
    CHECK(cloudHost(R"("provider":"gcp","target":"api","region":"us-central1-a")"));
    CHECK(!cloudHost(R"("provider":"amazon","target":"i-0123456789abcdef0")") && !cloudHost(R"("provider":"aws","target":"web-1")"));
    CHECK(!cloudHost(R"("provider":"azure","target":"vm")") && !cloudHost(R"("provider":"gcp","target":"api")"));
    CHECK(!cloudHost(R"("provider":"azure","target":"vm","resourceGroup":"rg","user":"ops@example.com")"));
    CHECK(!cloudHost(R"("provider":"azure","target":"vm","resourceGroup":"rg","resourceId":"jump-vm")"));

    auto agent = [](const char* name, const char* path) {
        agents::CustomAgent a;
        a.name = name;
        a.path = path;
        return agents::CheckCustomAgent(a, {}).empty();
    };
    CHECK(agent("My Tool", "C:\\Tools\\mytool.exe") && agent("My Tool", "wsl.exe"));
    CHECK(!agent("Claude Code", "wsl.exe") && !agent("My Tool", "C:\\Tools\\mytool.py") && !agent("My Tool", "mytool.exe --fast"));
    CHECK(agents::IsCustomAgentId("my-tool") && !agents::IsCustomAgentId("My Tool!"));

    ai::Server server;
    for (const char* ok : {"http://127.0.0.1:11434", "localhost:1234", "https://host/ollama", "[::1]:1234"}) CHECK(ai::ParseServer(ok, server));
    for (const char* bad : {"ftp://host", "http://me:pw@host", "http://host?x=1", "::1:1234"}) CHECK(!ai::ParseServer(bad, server));

    for (const char* ok : {"1", "2", "2:12345678"}) CHECK(vault::IsYubiKeySlot(ok));
    for (const char* bad : {"3", "slot 2"}) CHECK(!vault::IsYubiKeySlot(bad));
    CHECK(dosbox::IsEmulatorId("portable") && !dosbox::IsEmulatorId("my dosbox"));
    auto game = [](const char* json) {
        std::vector<std::string> why;
        return dosbox::ParseGames(ParsedJson("[{\"name\":\"n\",\"folder\":\"D:\\\\DOS\","s + json + "}]"), &why).size() == 1;
    };
    CHECK(game(R"("mounts":[{"drive":"D","path":"D:\\a.iso","type":"iso"}])"));
    CHECK(!game(R"("mounts":[{"drive":"C","path":"D:\\a"}])") && !game(R"("mounts":[{"drive":"D:","path":"D:\\a"}])"));
    CHECK(!game(R"("mounts":[{"drive":"D","path":"D:\\a","type":"cd"}])"));
}

// Every section that an error's Help button opens is in its help file, and no error is shown in a plain message box.
// --- AI agents controlling Termi-nous (src/AgentAccess.h, src/AgentPipe.h)

// Random bytes that aren't: each buffer filled with the next number, so that a test knows the code.
struct AgentRandom {
    unsigned char next = 0;
    bool works = true;
    bool operator()(void* data, size_t size) {
        std::memset(data, ++next, size);
        return works;
    }
};

void TestAgentRequests() {
    using namespace agent;
    Request r;
    std::string error;
    CHECK(ParseRequest(R"({"token":"t","keep_going":true,"ops":[{"op":"read","pane":3,"max_lines":"50"},{"op":"type","pane":"4","text":"ls","enter":"true"}]})", r, error));
    CHECK(r.token == "t" && r.keepGoing && r.ops.size() == 2 && r.ops[0].name == "read" && r.ops[0].args["pane"].asInt() == 3);
    CHECK(r.ops[0].args["max_lines"].isNumber() && r.ops[0].args["max_lines"].asInt() == 50);  // text from a command line
    CHECK(r.ops[1].args["pane"].asInt() == 4 && r.ops[1].args["enter"].asBool());
    CHECK(Json(9e15).asInt() == 2147483647 && Json(-1e300).asInt() == -2147483647 - 1 && Json(2147483647.0).asInt() == 2147483647 && Json(-3.9).asInt() == -3);
    CHECK(ParseRequest(R"({"ops":[{"op":"keys","pane":1,"keys":"ctrl+c  enter"}]})", r, error) && r.ops[0].args["keys"].size() == 2);
    for (const char* bad : {
             "", "{}", "[]", "nul", R"({"ops":[]})", R"({"ops":{}})", R"({"ops":[3]})", R"({"ops":[{}]})", R"({"ops":[{"op":3}]})",
             R"({"ops":[{"op":"list"}],"more":1})", R"({"ops":[{"op":"list"}],"token":1})", R"({"ops":[{"op":"list"}],"keep_going":"true"})",
             R"({"ops":[{"op":"format"}]})", R"({"ops":[{"op":"_run","pane":1}]})", R"({"ops":[{"op":"_wait","pane":1}]})",
             R"({"ops":[{"op":"list","pane":1}]})", R"({"ops":[{"op":"read"}]})", R"({"ops":[{"op":"read","pane":-1}]})",
             R"({"ops":[{"op":"read","pane":1.5}]})", R"({"ops":[{"op":"read","pane":"1x"}]})", R"({"ops":[{"op":"read","pane":""}]})",
             R"({"ops":[{"op":"read","pane":1e300}]})", R"({"ops":[{"op":"read","pane":null}]})", R"({"ops":[{"op":"type","pane":1,"text":5}]})",
             R"({"ops":[{"op":"type","pane":1,"text":"a","enter":"yes"}]})", R"({"ops":[{"op":"keys","pane":1,"keys":[]}]})",
             R"({"ops":[{"op":"keys","pane":1,"keys":[1]}]})", R"({"ops":[{"op":"keys","pane":1,"keys":"  "}]})", R"({"ops":[{"op":"save_host","set":[]}]})"}) {
        error.clear();
        const bool refused = !ParseRequest(bad, r, error) && !error.empty();
        if (!refused) std::printf("  taken: %s\n", bad);
        CHECK(refused);
    }
    std::string many = R"({"ops":[)";
    for (size_t i = 0; i < kMaxOps; ++i) many += R"({"op":"list"},)";
    CHECK(ParseRequest(many.substr(0, many.size() - 1) + "]}", r, error));
    CHECK(!ParseRequest(many + R"({"op":"list"}]})", r, error));
    CHECK(!ParseRequest(R"({"ops":[{"op":"list"}],"token":")" + std::string(kMaxRequest, 'a') + "\"}", r, error));
    CHECK(!ParseRequest(R"({"ops":)" + std::string(100000, '['), r, error));
    // What is said about it has nothing odd in it from the request.
    CHECK(!ParseRequest("{\"ops\":[{\"op\":\"a\\u001b[31m\\u202e\"}]}", r, error) && error.find("<U+001B>[31m<U+202E>") != std::string::npos);
}

void TestAgentPairing() {
    using namespace agent;
    AgentRandom random;
    Access a(std::ref(random));
    std::string code, error, message;
    bool ended = false;
    CHECK(a.Ask(" \x01 ", 0, code, error, message).empty() || code.size() == 9);
    a.RemoveAll();
    CHECK(a.Ask("   ", 0, code, error, message).empty() && error == "bad_request");

    std::string request = a.Ask("Claude", 1000, code, error, message);
    CHECK(request.size() == 16 && code.size() == 9 && code[4] == '-');
    CHECK(a.Ask("Other", 1000, code, error, message).empty() && error == "busy" && message.find("Claude") != std::string::npos);
    // Typed any way; good once.
    std::string typed;
    for (char c : code) typed += c == '-' ? ' ' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    CHECK(a.Enter("0000000000000000", typed, 1000, ended, error, message).empty() && error == "code_expired" && !ended);
    const std::string token = a.Enter(request, typed, 1000, ended, error, message);
    CHECK(token.size() == 69 && token.rfind("tnat_", 0) == 0 && ended);
    CHECK(RedactSecrets("x " + token + " y").find(token) == std::string::npos);
    CHECK(a.Enter(request, typed, 1000, ended, error, message).empty() && error == "code_expired");
    CHECK(a.Find(token, 2000) && a.Find(token, 2000)->name == "Claude");
    CHECK(!a.Find("", 2000) && !a.Find(token.substr(1), 2000) && !a.Find(token + "0", 2000));

    // Three wrong tries end it, and then the right one is no use; and another can't be asked for at once.
    request = a.Ask("B", 3000, code, error, message);
    CHECK(!request.empty());
    for (int i = 1; i <= Access::kTries; ++i) {
        CHECK(a.Enter(request, i == 1 ? "" : "WRONG-CODE", 3000, ended, error, message).empty());
        CHECK(ended == (i == Access::kTries) && error == (ended ? "code_expired" : "wrong_code"));
    }
    CHECK(a.Enter(request, code, 3000, ended, error, message).empty() && error == "code_expired");
    CHECK(a.Ask("B", 3000 + Access::kPauseMs - 1, code, error, message).empty() && error == "busy");
    // Closed by the user: the same.
    uint64_t now = 3000 + Access::kPauseMs;
    request = a.Ask("B", now, code, error, message);
    CHECK(!request.empty());
    a.EndRequest("other", now);
    a.EndRequest(request, now);
    CHECK(a.Enter(request, code, now, ended, error, message).empty() && a.Ask("B", now, code, error, message).empty());
    // Out of date to the millisecond.
    now += Access::kPauseMs;
    request = a.Ask("B", now, code, error, message);
    CHECK(a.Enter(request, code, now + Access::kCodeMs, ended, error, message).empty() && error == "code_expired");
    now += Access::kCodeMs;
    request = a.Ask("B", now, code, error, message);
    const std::string second = a.Enter(request, code, now + Access::kCodeMs - 1, ended, error, message);
    CHECK(!second.empty() && second != token);

    // No more than there may be; the user can send one away, and what it was allowed goes with it.
    now += Access::kCodeMs;
    for (size_t i = 2; i < Access::kMostAgents; ++i) CHECK(!a.Enter(a.Ask("C", now, code, error, message), code, now, ended, error, message).empty());
    CHECK(a.Agents(now).size() == Access::kMostAgents && a.Ask("D", now, code, error, message).empty() && error == "busy");
    const uint64_t id = a.Find(token, now)->id;
    a.Allow(id, "type:3");
    CHECK(a.IsAllowed(id, "type:3") && !a.IsAllowed(id, "type:4") && !a.IsAllowed(id + 1, "type:3"));
    a.Remove(id);
    CHECK(!a.Find(token, now) && !a.IsIn(id, now) && !a.IsAllowed(id, "type:3") && a.Find(second, now));
    // Let go when not heard from, or after the longest time.
    CHECK(a.Find(second, now + Access::kIdleMs - 1) && !a.Find(second, now + 2 * Access::kIdleMs));
    Access b(std::ref(random));
    const std::string third = b.Enter(b.Ask("E", 0, code, error, message), code, 0, ended, error, message);
    for (uint64_t t = 0; t < Access::kLongestMs; t += Access::kIdleMs / 2) CHECK(b.Find(third, t));
    CHECK(!b.Find(third, Access::kLongestMs));
    // Turned off: the code waiting goes too.
    request = b.Ask("F", Access::kLongestMs, code, error, message);
    b.RemoveAll();
    CHECK(b.Enter(request, code, Access::kLongestMs, ended, error, message).empty());
    // Without random numbers there is no code.
    random.works = false;
    CHECK(b.Ask("G", Access::kLongestMs, code, error, message).empty() && error == "failed");
}

// Every code but the right one is turned away: each letter wrong in its place, two swapped, cut short, too long, a megabyte,
// with odd bytes; the last code, another request's, and one from another program that asks at the same time.
void TestAgentWrongCodes() {
    using namespace agent;
    unsigned char next = 0;
    Access a([&](void* data, size_t size) {
        for (size_t i = 0; i < size; ++i) static_cast<unsigned char*>(data)[i] = static_cast<unsigned char>(next + i * 5);
        next += 3;
        return true;
    });
    std::string code, error, message;
    bool ended = false;
    uint64_t now = 0;
    const std::string letters = "23456789ABCDEFGHJKLMNPQRSTUVWXYZ";
    std::string request = a.Ask("A", now, code, error, message);
    const std::string first = code, firstRequest = request;
    // Each wrong one against a code that is being shown, which is then used, so that it was the code that was wrong.
    const auto refused = [&](const std::function<std::string(const std::string&)>& change) {
        const std::string wrong = change(code);
        const bool out = a.Enter(request, wrong, now, ended, error, message).empty() && error == "wrong_code" && !ended && a.Agents(now).empty() &&
                         message.find(code) == std::string::npos;
        const std::string token = a.Enter(request, code, now, ended, error, message);
        const bool good = !token.empty() && ended;
        a.RemoveAll();
        request = a.Ask("A", now, code, error, message);
        return out && good && !request.empty();
    };
    for (size_t at = 0; at < 9; ++at) {
        if (at == 4) continue;
        for (char c : letters + std::string("01IO \0\xFF", 7))
            CHECK(refused([&](std::string s) {
                s[at] = s[at] == c ? '!' : c;
                return s;
            }));
        CHECK(refused([&](const std::string& s) { return s.substr(0, at); }));
        CHECK(refused([&](std::string s) { return s.insert(at, 1, 'A'); }));
        CHECK(refused([&](std::string s) { return s.insert(at, 1, '\0'); }));
    }
    CHECK(refused([](std::string s) {
        std::swap(s[0], s[1]);
        return s;
    }));
    CHECK(refused([](const std::string& s) { return s + s; }));
    CHECK(refused([](const std::string& s) { return s + std::string(1, '\0'); }));
    CHECK(refused([](const std::string& s) { return s + std::string(1 << 20, 'A'); }));
    CHECK(refused([](const std::string&) { return std::string(1 << 20, '-'); }));
    CHECK(refused([](const std::string&) { return std::string("\xEF\xBC\xA1\xEF\xBC\xA2", 6); }));  // letters that look the same
    CHECK(refused([&](const std::string&) { return first; }));                                     // the last one
    CHECK(refused([&](const std::string&) { return request; }));
    // The right code for another request: not even a try.
    for (const std::string& other : {std::string(), firstRequest, request + "0", request.substr(1), std::string(1 << 20, '0')}) {
        CHECK(a.Enter(other, code, now, ended, error, message).empty() && error == "code_expired" && !ended);
    }
    // No code is shown: nothing is right, an empty one least of all.
    a.RemoveAll();
    for (const std::string& none : {std::string(), std::string("-"), code}) CHECK(a.Enter("", none, now, ended, error, message).empty() && a.Enter(request, none, now, ended, error, message).empty());
    CHECK(a.Agents(now).empty() && !a.Find("", now));

    // Many at once: three tries between them all, and one token at most.
    for (int round = 0; round < 50; ++round) {
        now += Access::kPauseMs;
        request = a.Ask("A", now, code, error, message);
        CHECK(!request.empty());
        std::atomic<int> tokens{0}, tries{0};
        std::vector<std::thread> threads;
        for (int i = 0; i < 6; ++i)
            threads.emplace_back([&, i] {
                std::string why, what;
                bool over = false;
                if (!a.Enter(request, i < 3 && round % 2 == 0 ? code : "WRONG-ONE", now, over, why, what).empty()) ++tokens;
                else if (why == "wrong_code" || over) ++tries;
                (void)a.Agents(now);
                (void)a.Find("tnat_", now);
            });
        for (std::thread& t : threads) t.join();
        CHECK(tokens == static_cast<int>(a.Agents(now).size()) && tokens <= 1 && tries <= Access::kTries && (round % 2 == 0 || tokens == 0));
        a.RemoveAll();
    }
}

void TestAgentPermissions() {
    using namespace agent;
    for (const char* never : {"secretVault", "agentAccess", "vault.open", "vault.anything"}) CHECK(ActionRisk(never) == Risk::Never);
    for (const char* ask : {"paste", "closePane", "rerunCommand", "toggleBroadcast", "newElevatedTab", "restoreSettings", "uploadSettings", "some.plugin",
                            "exportSession", "notKnownYet", ""})
        CHECK(ActionRisk(ask) == Risk::Ask);
    CHECK(ActionRisk("nextTab") == Risk::Free && ActionNeedsPane("paste") && ActionNeedsPane("ssh.files") && !ActionNeedsPane("about"));
    CHECK(SettingRisk("agentAccess") == Risk::Never && SettingRisk("hostLookup") == Risk::Never && SettingRisk("fontSize") == Risk::Free);
    CHECK(SettingRisk("profiles") == Risk::Ask && SettingRisk("notKnownYet") == Risk::Ask);
    const Json marked = ParsedJson(R"([{"name":"a","production":true},{"name":"b"}])");
    CHECK(KeepsProductionMarks(marked, marked) && KeepsProductionMarks(Json(), marked) && !KeepsProductionMarks(marked, Json()));
    CHECK(KeepsProductionMarks(marked, ParsedJson(R"([{"name":"b","production":true},{"name":"a","production":true,"x":1}])")));
    CHECK(!KeepsProductionMarks(marked, ParsedJson(R"([{"name":"a"},{"name":"b","production":true}])")));  // moved to another
    CHECK(!KeepsProductionMarks(ParsedJson(R"({"x":[{"host":"h","production":true}]})"), ParsedJson(R"({"x":[{"host":"h","production":"true"}]})")));
    CHECK(!KeepsProductionMarks(ParsedJson(R"({"a":[{"host":"h","production":true}]})"), ParsedJson(R"({"a":[{"host":"h"}],"b":[{"host":"h","production":true}]})")));

    const Json shown = WithoutSecrets(ParsedJson(
        R"({"a":{"password":"p1","passwordFrom":"","API_Key":"p2","environment":{"HOME":"p3"},"secretKey":{"x":"p4"}},"b":["ssh -p p5","tnat_)" + std::string(64, 'a') +
        R"("],"tokens":true,"fontSize":12})"));
    const std::string text = shown.Dump(-1);
    for (const char* secret : {"p1", "p2", "p3", "p4", "tnat_"}) CHECK(text.find(secret) == std::string::npos);
    CHECK(shown["fontSize"].asInt() == 12 && shown["tokens"].asBool() && shown["a"]["environment"].has("HOME") && shown["a"]["passwordFrom"].asString("x").empty());

    CHECK(Spelled("ls \xE2\x80\xAE x\x1b\t") == "ls <U+202E> x<U+001B><U+0009>");
    CHECK(Spelled("a\nb") == "a\xE2\x8F\x8E\nb" && Spelled("caf\xC3\xA9 \xE7\x95\x8C") == "caf\xC3\xA9 \xE7\x95\x8C");
}

void TestAgentReading() {
    using namespace agent;
    Terminal t(20, 4, 100);
    t.Feed("one\r\ntwo\r\n$ ");
    PaneText first = ReadPane(t, "", 200);
    CHECK(first.text == "one\ntwo\n$ " || first.text == "one\ntwo\n$");
    CHECK(first.whole && first.omitted == 0 && !first.unchanged);
    CHECK(ReadPane(t, first.cursor, 200).unchanged && ReadPane(t, first.cursor, 200).text.empty());
    t.Feed("ls\r\na.txt\r\n$ ");
    PaneText more = ReadPane(t, first.cursor, 200);
    CHECK(!more.whole && !more.unchanged && more.text.rfind("$ ls\na.txt\n$", 0) == 0);
    for (int i = 0; i < 300; ++i) t.Feed("line " + std::to_string(i) + "\r\n");
    PaneText part = ReadPane(t, more.cursor, 5);
    CHECK(!part.whole && part.omitted > 0 && part.text.find("line 299") != std::string::npos && part.text.find("line 290") == std::string::npos);
    CHECK(std::count(part.text.begin(), part.text.end(), '\n') <= 5);
    // Cursors that aren't, or from a pane of another width: all afresh.
    for (const char* bad : {"x", "1.2.3", "1.-5.20.0", "99999999999999999999999.1.20.0", "999999.1.20.0", "1.999999999.20.0", "1.1.21.0"}) CHECK(ReadPane(t, bad, 5).whole);
    CHECK(ReadPane(t, std::string(5000, '1'), 0).whole);
    // A full-screen program: its screen.
    t.Feed("\x1b[?1049h\x1b[2J\x1b[Hfull");
    PaneText full = ReadPane(t, part.cursor, 200);
    CHECK(full.whole && full.text.rfind("full", 0) == 0 && full.text.find("line") == std::string::npos);
    // Secrets, also when a line of a key is all that is asked for.
    Terminal s(80, 10, 100);
    s.Feed("tnat_" + std::string(64, 'b') + "\r\n-----BEGIN OPENSSH PRIVATE KEY-----\r\n");
    for (int i = 0; i < 6; ++i) s.Feed("b3BlbnNzaC1rZXktdjEAAAAABG5vbmUAAAAEbm9uZQAAAAAAAAABAAAAMwAAAAtzc2gtZW\r\n");
    CHECK(ReadPane(s, "", 200).text.find("tnat_") == std::string::npos);
    CHECK(ReadPane(s, "", 3).text.find("b3Blbn") == std::string::npos);
    Terminal narrow(12, 10, 100);  // where the key's first line takes three
    narrow.Feed("-----BEGIN PRIVATE KEY-----\r\nabcdef\r\nghi\r\n");
    for (int lines = 1; lines < 8; ++lines) CHECK(ReadPane(narrow, "", lines).text.find("ghi") == std::string::npos);
}

void TestAgentServing() {
    using namespace agent;
    AgentRandom random;
    Access access(std::ref(random));
    uint64_t now = 0;
    std::string code;
    std::vector<std::string> did, asked;
    int answer = 0, looks = 0, changes = 0;
    bool canShow = true, on = true;
    std::string pane = "prod";  // what the question is about, as it is when the operation is done
    Hooks h;
    h.now = [&] { return now; };
    h.pause = [&] { return on; };
    h.agentsChanged = [&] { ++changes; };
    h.hideCode = [&](const std::string&) { code.clear(); };
    h.showCode = [&](const std::string&, const std::string&, const std::string& c, std::string& why) {
        code = c;
        why = "no";
        return canShow;
    };
    h.ask = [&](const Agent& by, const Question& q) {
        asked.push_back(q.text);
        if (answer == 9) access.Remove(by.id);
        if (answer == 8) {
            pane = "another";
            answer = 1;
        }
        return answer;
    };
    h.run = [&](const Agent&, const Op& op, const std::string& allowed) {
        Outcome out;
        if (op.name == "type") {
            const Question q{"type:1", "type into " + pane};
            if (allowed != q.text) {
                out.question = q;
                return out;
            }
        }
        if (op.name == "close") throw std::runtime_error("boom");
        if (op.name == "focus") return Fail("no_such_pane", "gone");
        if (op.name == "settings") out.result.set("value", std::string(kMaxAnswer, 'a'));
        if (op.name == "wait" || (op.name == "_wait" && ++looks < 3)) {
            out.then = Op{"_wait", op.args};
            return out;
        }
        did.push_back(op.name);
        return out;
    };
    const auto ask = [&](const std::string& ops, const std::string& token, bool keepGoing = false) {
        return ParsedJson(Serve(R"({"token":")" + token + R"(","keep_going":)" + (keepGoing ? "true" : "false") + R"(,"ops":[)" + ops + "]}", access, h));
    };
    const auto errorOf = [](const Json& j, size_t i = 0) { return j["results"].at(i)["error"].asString(); };
    const std::string type = R"({"op":"type","pane":1,"text":"x"})";

    // Nothing without being let in, and the code is never in an answer.
    for (const OpSpec& spec : Ops()) {
        const std::string name = spec.name;
        if (name == "pair" || name == "pair_code") continue;
        std::string op = "{\"op\":\"" + name + "\"";
        for (const Param& p : spec.params)
            if (p.required) op += std::string(",\"") + p.name + "\":" + (p.type == 'n' ? "1" : p.type == 'o' ? "{}" : "\"a\"");
        CHECK(errorOf(ask(op + "}", "tnat_x")) == "not_paired");
    }
    CHECK(did.empty() && asked.empty());
    canShow = false;
    CHECK(errorOf(ask(R"({"op":"pair","name":"A"})", "")) == "failed" && changes == 0);
    canShow = true;
    now += Access::kPauseMs;
    const Json pairing = ask(R"({"op":"pair","name":"A"})", "");
    CHECK(pairing["ok"].asBool() && pairing.Dump(-1).find(code) == std::string::npos && pairing.Dump(-1).find(code.substr(0, 4) + code.substr(5)) == std::string::npos);
    const std::string request = pairing["results"].at(0)["request"].asString();
    const Json in = ask(R"({"op":"pair_code","request":")" + request + R"(","code":")" + code + "\"}", "");
    const std::string token = in["results"].at(0)["token"].asString();
    CHECK(!token.empty() && code.empty() && changes == 1);

    // One after another, to the first that fails, or all.
    CHECK(ask(R"({"op":"list"},{"op":"hosts"})", token)["ok"].asBool() && did == std::vector<std::string>({"list", "hosts"}));
    Json j = ask(R"({"op":"focus","pane":1},{"op":"list"})", token);
    CHECK(!j["ok"].asBool() && j["results"].size() == 1 && errorOf(j) == "no_such_pane");
    j = ask(R"({"op":"focus","pane":1},{"op":"list"})", token, true);
    CHECK(!j["ok"].asBool() && j["results"].size() == 2 && j["results"].at(1)["ok"].asBool());
    CHECK(errorOf(ask(R"({"op":"settings"})", token)) == "too_large");
    CHECK(ParsedJson(Serve(R"({"token":")" + token + R"(","ops":[{"op":"close","pane":1}]})", access, h))["error"].asString() == "failed");
    CHECK(ask(R"({"op":"wait","pane":1,"for":"quiet"})", token)["ok"].asBool() && looks == 3);

    // Asked: no, once, something else by the time of the yes (asked again), and until it goes.
    did.clear();
    CHECK(errorOf(ask(type, token)) == "denied" && did.empty() && asked.size() == 1);
    answer = 1;
    j = ask(type, token);
    CHECK(j["ok"].asBool() && did.size() == 1 && asked.size() == 2 && j["results"].at(0)["not_asked_again"].isNull());
    answer = 8;
    CHECK(ask(type, token)["ok"].asBool() && asked.size() == 4 && asked.back() == "type into another" && did.size() == 2);
    answer = 2;
    j = ask(type + "," + type + R"(,{"op":"list"})", token);
    CHECK(j["ok"].asBool() && asked.size() == 5 && did.size() == 5);
    // It is told that the user won't be asked.
    CHECK(j["results"].at(0)["not_asked_again"].asBool() && j["results"].at(1)["not_asked_again"].asBool() && j["results"].at(2)["not_asked_again"].isNull());
    // Turned off while waiting; sent away while asked; and then it is out.
    on = false;
    looks = 0;
    CHECK(errorOf(ask(R"({"op":"wait","pane":1,"for":"quiet"})", token)) == "not_paired");
    on = true;
    h.run = [&](const Agent&, const Op&, const std::string&) {
        Outcome out;
        out.question = Question{"other", "?"};
        return out;
    };
    answer = 9;
    CHECK(errorOf(ask(type, token)) == "not_paired" && errorOf(ask(R"({"op":"list"})", token)) == "not_paired");
    CHECK(ParsedJson(Serve("junk", access, h))["error"].asString() == "bad_request");
}

// The guide agents follow has every operation with its parameters, and every error there is.
void TestAgentGuide() {
    const auto read = [](const char* file) {
        std::ifstream in(std::filesystem::path(TN_SOURCE_DIR) / file, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    };
    const std::string guide = read("docs/agent-guide.md");
    // The header that makes SKILL.md, which has the guide in it, a skill: from the first byte, with a name and a description.
    std::smatch header;
    std::string skill = read("src/SKILL.md.in");
    skill.erase(std::remove(skill.begin(), skill.end(), '\r'), skill.end());
    CHECK(std::regex_search(skill, header, std::regex("^---\nname: ([a-z0-9-]{1,64})\ndescription: ([^\n]+)\n---\n\n@AGENT_GUIDE@\n$")));
    CHECK(header.size() == 3 && header[2].length() <= 1024 && header[2].str().find(": ") == std::string::npos);
    std::istringstream lines(guide);
    std::map<std::string, std::string> rows;
    std::string all;
    for (std::string line; std::getline(lines, line);)
        if (line.rfind("| `", 0) == 0) rows[line.substr(3, line.find('`', 3) - 3)] += line;
    for (const agent::OpSpec& spec : agent::Ops()) {
        const std::string name = spec.name;
        const bool pairing = name == "pair" || name == "pair_code";
        if (!pairing && !rows.count(name)) std::printf("  the guide has no row for %s\n", spec.name);
        CHECK(pairing || rows.count(name));
        for (const agent::Param& p : spec.params) {
            const bool there = pairing ? guide.find(std::string(" ") + p.name + "=") != std::string::npos : rows[name].find("`" + std::string(p.name) + "`") != std::string::npos;
            if (!there) std::printf("  the guide has no %s of %s\n", p.name, spec.name);
            CHECK(there);
        }
    }
    const std::string source = read("src/AgentHost.cpp") + read("src/AgentAccess.cpp") + read("src/AgentClient.cpp");
    const std::regex words(R"re((?:Fail\(|Problem\(|error = )"([a-z_]+)")re");
    int found = 0;
    for (std::sregex_iterator i(source.begin(), source.end(), words), end; i != end; ++i, ++found) {
        const bool there = guide.find("`" + (*i)[1].str() + "`") != std::string::npos;
        if (!there) std::printf("  the guide has no error %s\n", (*i)[1].str().c_str());
        CHECK(there);
    }
    CHECK(found > 40);
    for (const char* key : {"enter", "tab", "esc", "up", "pageup", "home", "delete", "f5", "ctrl+c", "shift+tab", "alt+b"}) {
        KeyChord chord;
        CHECK(ParseKeyChord(key, chord));
    }
}

#ifdef _WIN32
void TestAgentPipe() {
    using namespace agent;
    const std::wstring name = L"\\\\.\\pipe\\Termi-nous-agent-test-" + std::to_wstring(GetCurrentProcessId());
    std::string answer, error;
    CHECK(PipeName().rfind(L"\\\\.\\pipe\\Termi-nous-agent-", 0) == 0);
    CHECK(!PipeCall(name, L"", "x", answer, error) && error == "off");
    std::atomic<int> gone{0};
    PipeServer* self = nullptr;
    PipeServer server([&](const std::string& request, const std::function<bool()>& connected) {
        if (request == "wait") {
            while (self->Pause(10) && connected()) {}
            ++gone;
        }
        return request + "!";
    });
    self = &server;
    CHECK(server.Start(name, error));
    CHECK(PipeCall(name, L"", "hello", answer, error) && answer == "hello!");
    const std::string big(kMaxRequest, 'a');
    CHECK(PipeCall(name, L"", big, answer, error) && answer.size() == big.size() + 1);
    CHECK(!PipeCall(name, L"", big + "a", answer, error));
    // Another program's pipe of that name isn't taken for Termi-nous, nor made beside it.
    CHECK(!PipeCall(name, L"C:\\Windows\\notepad.exe", "hello", answer, error) && error.find("isn't the Termi-nous") != std::string::npos);
    PipeServer second([](const std::string&, const std::function<bool()>&) { return std::string(); });
    CHECK(!second.Start(name, error) && !error.empty());

    // Junk, and clients that hang up: served as before afterwards.
    const auto open = [&] {
        HANDLE pipe = INVALID_HANDLE_VALUE;
        for (int i = 0; i < 100 && pipe == INVALID_HANDLE_VALUE; ++i) {
            pipe = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
            if (pipe == INVALID_HANDLE_VALUE) Sleep(20);
        }
        CHECK(pipe != INVALID_HANDLE_VALUE);
        return pipe;
    };
    for (const std::string& junk : {std::string(), std::string("\x01"), std::string("\xFF\xFF\xFF\xFF", 4), std::string("\x10\0\0\0abc", 7), std::string("\0\0\0\0", 4)})
        for (int i = 0; i < 6; ++i) {
            HANDLE pipe = open();
            DWORD written = 0;
            if (!junk.empty()) WriteFile(pipe, junk.data(), static_cast<DWORD>(junk.size()), &written, nullptr);
            CloseHandle(pipe);
        }
    HANDLE waiting = open();
    DWORD written = 0;
    CHECK(WriteFile(waiting, "\x04\0\0\0wait", 8, &written, nullptr));
    Sleep(100);
    CHECK(gone == 0);
    CloseHandle(waiting);
    for (int i = 0; i < 200 && gone == 0; ++i) Sleep(10);
    CHECK(gone == 1);
    std::vector<std::thread> clients;
    std::atomic<int> good{0};
    for (int i = 0; i < 8; ++i)
        clients.emplace_back([&, i] {
            std::string got, why;
            for (int k = 0; k < 20; ++k)
                if (PipeCall(name, L"", std::to_string(i * 100 + k), got, why) && got == std::to_string(i * 100 + k) + "!") ++good;
        });
    for (std::thread& c : clients) c.join();
    CHECK(good == 160);
    // Stopped while one waits: cut off soon.
    std::thread cut([&] {
        std::string got, why;
        PipeCall(name, L"", "wait", got, why);
    });
    Sleep(200);
    const ULONGLONG start = GetTickCount64();
    server.Stop();
    cut.join();
    CHECK(GetTickCount64() - start < 3000 && gone == 2);
    CHECK(!PipeCall(name, L"", "hello", answer, error) && error == "off");
}

// The pipe's two ends against one that doesn't keep to the rules: lengths that don't fit, pieces, hanging up at any point.
// Built with AddressSanitizer, a byte written past a buffer stops the program; and no handle may be left.
void TestAgentPipeAbuse() {
    using namespace agent;
    const std::wstring name = L"\\\\.\\pipe\\Termi-nous-agent-abuse-" + std::to_wstring(GetCurrentProcessId());
    std::string answer, error;
    const auto frame = [](uint32_t size, const std::string& body) { return std::string(reinterpret_cast<const char*>(&size), 4) + body; };
    const auto open = [&] {
        HANDLE pipe = INVALID_HANDLE_VALUE;
        for (int i = 0; i < 200 && pipe == INVALID_HANDLE_VALUE; ++i) {
            pipe = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
            if (pipe == INVALID_HANDLE_VALUE) Sleep(10);
        }
        return pipe;
    };
    DWORD before = 0;
    for (int round = 0; round < 12; ++round) {
        std::atomic<int> wrong{0};
        PipeServer server([&](const std::string& request, const std::function<bool()>&) {
            if (request != "good" && request != std::string(1000, 'p') && !request.empty()) ++wrong;
            return request;
        });
        CHECK(server.Start(name, error));
        const auto send = [&](const std::string& bytes, size_t piece) {
            HANDLE pipe = open();
            CHECK(pipe != INVALID_HANDLE_VALUE);
            for (size_t at = 0; at < bytes.size(); at += piece) {
                DWORD written = 0;
                if (!WriteFile(pipe, bytes.data() + at, static_cast<DWORD>(std::min(piece, bytes.size() - at)), &written, nullptr)) break;
            }
            CloseHandle(pipe);
        };
        for (uint32_t size : {static_cast<uint32_t>(kMaxRequest), static_cast<uint32_t>(kMaxRequest) + 1, 0x7FFFFFFFu, 0x80000000u, 0xFFFFFFFCu, 0xFFFFFFFFu})
            for (size_t body : {size_t{0}, size_t{1}, size_t{70000}}) send(frame(size, std::string(body, 'x')), 1 << 20);  // more, or less, than is there
        for (size_t cut = 0; cut < 8; ++cut) send(frame(4, "good").substr(0, cut), 1);
        send(frame(4, "good") + std::string(100000, 'x'), 1 << 20);  // and more after it
        send(frame(1000, std::string(1000, 'p')), 1);                // a byte at a time
        CHECK(PipeCall(name, L"", "good", answer, error) && answer == "good" && wrong == 0);
        CHECK(PipeCall(name, L"", "", answer, error) && answer.empty());
        // Stopped with a request half sent, and one whose answer isn't read.
        HANDLE half = open(), unread = open();
        DWORD written = 0;
        WriteFile(half, frame(4, "go").data(), 6, &written, nullptr);
        WriteFile(unread, frame(4, "good").data(), 8, &written, nullptr);
        const ULONGLONG start = GetTickCount64();
        server.Stop();
        server.Stop();  // twice is once
        CHECK(GetTickCount64() - start < 3000);
        CloseHandle(half);
        CloseHandle(unread);
        if (round == 1) before = HandlesOfThisProcess();
    }
    CHECK(HandlesOfThisProcess() <= before + 4);

    // A program that answers wrongly: the client gives up, with why, and takes nothing it didn't get whole.
    for (const std::string& reply : {std::string(), std::string("\x01"), frame(5, "good"), frame(0xFFFFFFFFu, "good"), frame(0x80000000u, ""),
                                     frame(static_cast<uint32_t>(kMaxAnswer) + 64 * 1024 + 1, std::string(1000, 'x')), frame(4, "good")}) {
        HANDLE pipe = CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX, PIPE_TYPE_BYTE | PIPE_WAIT, 1, 65536, 65536, 0, nullptr);
        CHECK(pipe != INVALID_HANDLE_VALUE);
        std::thread liar([&] {
            ConnectNamedPipe(pipe, nullptr);
            char got[64];
            DWORD n = 0, all = 0;
            while (all < 9 && ReadFile(pipe, got, sizeof(got), &n, nullptr) && n > 0) all += n;
            if (!reply.empty()) WriteFile(pipe, reply.data(), static_cast<DWORD>(reply.size()), &n, nullptr);
            if (reply == frame(4, "good")) FlushFileBuffers(pipe);
            else Sleep(20);
            CloseHandle(pipe);
        });
        error.clear();
        const bool taken = PipeCall(name, L"", "hello", answer, error);
        liar.join();
        CHECK(taken == (reply == frame(4, "good")) && (taken ? answer == "good" : !error.empty()));
    }
}

// termi-nous-agent.exe, given what no one should give it: it says what is wrong, and nothing is sent.
void TestAgentCommand() {
    namespace fs = std::filesystem;
    std::wstring self(32768, L'\0');
    self.resize(GetModuleFileNameW(nullptr, self.data(), static_cast<DWORD>(self.size())));
    const fs::path program = fs::path(self).parent_path() / L"termi-nous-agent.exe";
    if (!fs::exists(program)) {
        std::printf("termi-nous-agent.exe isn't built: not tested\n");
        return;
    }
    const fs::path folder = fs::temp_directory_path() / ("tn-agent-command-" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(folder);
    const auto run = [&](const std::wstring& words, const std::string& input, std::string& output) {
        std::ofstream(folder / "in", std::ios::binary) << input;
        SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = CreateFileW((folder / "in").c_str(), GENERIC_READ, FILE_SHARE_READ, &inherit, OPEN_EXISTING, 0, nullptr);
        si.hStdOutput = CreateFileW((folder / "out").c_str(), GENERIC_WRITE, FILE_SHARE_READ, &inherit, CREATE_ALWAYS, 0, nullptr);
        si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
        PROCESS_INFORMATION pi{};
        std::wstring line = L"\"" + program.wstring() + L"\" " + words;
        DWORD code = 999;
        if (CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
            if (WaitForSingleObject(pi.hProcess, 60000) == WAIT_OBJECT_0) GetExitCodeProcess(pi.hProcess, &code);
            else TerminateProcess(pi.hProcess, 998);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
        CloseHandle(si.hStdInput);
        CloseHandle(si.hStdOutput);
        std::ifstream in(folder / "out", std::ios::binary);
        output.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        return code;
    };
    std::string out;
    const auto refused = [&](const std::wstring& words, const std::string& input) {
        const DWORD code = run(words, input, out);
        const bool good = code == 2 && ParsedJson(out)["error"].isString();
        if (!good) std::printf("  termi-nous-agent %ls: %lu, %s\n", words.substr(0, 60).c_str(), code, out.substr(0, 200).c_str());
        return good;
    };
    for (const std::string& input : {std::string(), std::string("nul"), std::string("3"), std::string(1, '\0'), std::string("\xFF\xFE{\0", 4), std::string(100000, '['),
                                     std::string((1 << 20) + 70000, 'a'), "{\"ops\":\"" + std::string(2 << 20, 'a') + "\"}"})
        CHECK(refused(L"-", input));
    CHECK(refused(L"- more", "[]"));
    for (const std::wstring& words : {std::wstring(L"read pane"), std::wstring(L"read =3"), std::wstring(L"read \"\""), L"type " + std::wstring(32000, L'a')}) CHECK(refused(words, ""));
    // As far as the pipe: the Termi-nous next to it isn't running, and another isn't taken for it.
    for (const std::wstring& words : {std::wstring(L"\"\""), L"type text=" + std::wstring(32000, L'\x754C'), std::wstring(L"set value={ set=[ x="), std::wstring(L"type text=\xD800")})
        CHECK(refused(words, ""));
    for (const size_t length : {size_t{1}, size_t{254}, size_t{255}, size_t{256}, size_t{257}, size_t{30000}}) {
        SetEnvironmentVariableW(L"TERMINOUS_AGENT_TOKEN", std::wstring(length, L't').c_str());
        CHECK(refused(L"list", ""));
    }
    SetEnvironmentVariableW(L"TERMINOUS_AGENT_TOKEN", nullptr);
    std::error_code ec;
    fs::remove_all(folder, ec);
}

// The window that shows a code, and the one that asks: opened, clicked by a program, closed and destroyed over and over,
// with nothing left behind. The clipboard isn't touched, as only a real click can copy the code.
void TestAgentWindows() {
    const HMONITOR monitor = MonitorFromPoint(POINT{}, MONITOR_DEFAULTTOPRIMARY);
    const auto pump = [] {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
    };
    const auto window = [] {
        HWND found = nullptr;
        for (HWND h = nullptr; (h = FindWindowExW(nullptr, h, L"TermiNousAgentBox", nullptr)) != nullptr;) {
            DWORD process = 0;
            GetWindowThreadProcessId(h, &process);
            if (process == GetCurrentProcessId()) found = h;
        }
        return found;
    };
    const auto label = [](HWND h) {
        std::wstring s(4096, L'\0');
        s.resize(static_cast<size_t>(GetWindowTextW(h, s.data(), static_cast<int>(s.size()))));
        return s;
    };
    DWORD gdi = 0, user = 0, handles = 0;
    int notShown = 0;
    for (int round = 0; round < 24; ++round) {
        std::vector<int> chosen;
        AgentBox::Contents contents;
        contents.title = L"Test";
        contents.text = std::wstring(round % 4 == 3 ? 5000 : 20, L'w');
        contents.buttons = {L"No", L"Yes", L"Always"};
        const bool code = round % 2 == 0;
        if (code) contents.code = "ABCD-EFGH";
        else contents.detail = std::wstring(round % 4 == 1 ? 300000 : 0, L'\n') + L"x";
        contents.lifeMs = round % 6 == 5 ? 10 : 60000;
        {
            AgentBox box(GetModuleHandleW(nullptr), monitor, contents, [&](int button) { chosen.push_back(button); });
            if (!box.shown()) {  // where Windows can't keep it out of screenshots
                CHECK(code && !box.problem().empty());
                ++notShown;
                continue;
            }
            pump();
            const HWND hwnd = window();
            CHECK(hwnd != nullptr);
            const HWND yes = GetDlgItem(hwnd, 101), always = GetDlgItem(hwnd, 102), no = GetDlgItem(hwnd, 100);
            for (HWND button : {yes, always}) {  // a program can't say yes, nor copy the code
                SendMessageW(button, BM_CLICK, 0, 0);
                for (WPARAM key : {VK_RETURN, VK_SPACE}) PostMessageW(button, WM_KEYDOWN, key, 0);
                PostMessageW(button, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(5, 5));
                PostMessageW(button, WM_LBUTTONUP, 0, MAKELPARAM(5, 5));
                PostMessageW(hwnd, WM_COMMAND, GetDlgCtrlID(button), reinterpret_cast<LPARAM>(button));
            }
            PostMessageW(no, WM_KEYDOWN, VK_TAB, 0);
            pump();
            CHECK((contents.lifeMs == 10 || chosen.empty()) && label(yes) == L"Yes" && label(always) == L"Always");
            if (code)  // nor read it from the window
                for (HWND h = nullptr; (h = FindWindowExW(hwnd, h, nullptr, nullptr)) != nullptr;) CHECK(label(h).find(L"ABCD") == std::wstring::npos);
            if (contents.lifeMs == 10) {
                Sleep(60);
                pump();
            } else if (round % 3 == 0) {
                SendMessageW(no, BM_CLICK, 0, 0);
            } else if (round % 3 == 1) {
                SendMessageW(hwnd, WM_CLOSE, 0, 0);
            }
            const bool ended = contents.lifeMs == 10 || round % 3 != 2;
            for (int again = 0; ended && again < 2; ++again) {
                SendMessageW(hwnd, WM_CLOSE, 0, 0);
                SendMessageW(no, BM_CLICK, 0, 0);
            }
            CHECK(chosen == (ended ? std::vector<int>{0} : std::vector<int>{}));  // once, however often it is said
            if (!ended) PostMessageW(hwnd, WM_CLOSE, 0, 0);                       // on its way when the window goes
        }
        pump();
        CHECK(!window() && chosen.size() <= 1);
        if (round == 7) {
            gdi = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
            user = GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS);
            handles = HandlesOfThisProcess();
        }
    }
    CHECK(GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS) <= gdi + 2 && GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS) <= user + 2);
    CHECK(HandlesOfThisProcess() <= handles + 4);
    if (notShown) std::printf("The window with the code couldn't be shown here: %d times not tested\n", notShown);
}
#endif

// Filter-as-you-type comboboxes (DialogKit.h): an editable combo narrows its list as the user
// types, without regard to case, and a whole entry restores the full list; a fixed-list combo is
// left alone.
#ifdef _WIN32
void TestComboFilter() {
    HWND parent = CreateWindowExW(0, L"STATIC", L"", WS_OVERLAPPED, 0, 0, 100, 100, nullptr, nullptr, nullptr, nullptr);
    CHECK(parent != nullptr);
    auto makeCombo = [&](DWORD type) {
        return CreateWindowExW(0, L"ComboBox", L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | type, 0, 0, 120, 200, parent,
                               nullptr, GetModuleHandleW(nullptr), nullptr);
    };
    auto addItems = [](HWND combo) {
        for (const wchar_t* s : {L"Apple", L"Banana", L"Cherry", L"Date"})
            SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s));
    };
    auto count = [](HWND combo) { return static_cast<int>(SendMessageW(combo, CB_GETCOUNT, 0, 0)); };
    auto item = [](HWND combo, int i) {
        const LRESULT len = SendMessageW(combo, CB_GETLBTEXTLEN, i, 0);
        if (len <= 0) return std::wstring();
        std::wstring s(static_cast<size_t>(len) + 1, L'\0');
        SendMessageW(combo, CB_GETLBTEXT, i, reinterpret_cast<LPARAM>(s.data()));
        s.resize(static_cast<size_t>(len));
        return s;
    };
    auto contains = [&](HWND combo, const wchar_t* text) {
        for (int i = 0; i < count(combo); ++i)
            if (item(combo, i) == text) return true;
        return false;
    };
    // Type what the user would: set the text, leave the caret after it, and raise EN_CHANGE, as
    // the combo's edit box does. The filter is not to move the caret.
    auto type = [](HWND combo, const wchar_t* text) {
        SetWindowTextW(combo, text);
        const WORD end = static_cast<WORD>(GetWindowTextLengthW(combo));
        SendMessageW(combo, CB_SETEDITSEL, 0, MAKELPARAM(end, end));
        SendMessageW(combo, WM_COMMAND, static_cast<WPARAM>(EN_CHANGE << 16), 0);
    };
    auto caret = [](HWND combo) { return static_cast<int>(SendMessageW(combo, CB_GETEDITSEL, 0, 0) & 0xffff); };
    auto text = [](HWND combo) {
        std::wstring t(static_cast<size_t>(GetWindowTextLengthW(combo)) + 1, L'\0');
        t.resize(static_cast<size_t>(GetWindowTextW(combo, &t[0], static_cast<int>(t.size()))));
        return t;
    };

    {
        HWND combo = makeCombo(CBS_DROPDOWN);
        CHECK(combo != nullptr);
        addItems(combo);
        CHECK(count(combo) == 4);
        EnableComboFilter(combo);

        type(combo, L"a");  // narrows to the entries containing an "a": Apple, Banana, Date
        CHECK(count(combo) == 3 && contains(combo, L"Apple") && contains(combo, L"Banana") && contains(combo, L"Date") &&
              !contains(combo, L"Cherry"));
        CHECK(text(combo) == L"a" && caret(combo) == 1);  // the text and caret stay as the user left them

        type(combo, L"ch");  // narrows further, from the whole list it keeps
        CHECK(count(combo) == 1 && item(combo, 0) == L"Cherry");
        CHECK(text(combo) == L"ch" && caret(combo) == 2);

        type(combo, L"Date");  // a whole entry: the full list comes back
        CHECK(count(combo) == 4 && contains(combo, L"Cherry"));
        CHECK(text(combo) == L"Date" && caret(combo) == 4);

        type(combo, L"APPLE");  // matched without regard to case
        CHECK(count(combo) == 1 && item(combo, 0) == L"Apple");
        CHECK(text(combo) == L"APPLE" && caret(combo) == 5);

        DestroyWindow(combo);
    }

    {
        HWND combo = makeCombo(CBS_DROPDOWNLIST);
        CHECK(combo != nullptr);
        addItems(combo);
        EnableComboFilter(combo);
        CHECK(count(combo) == 4);  // nothing subclassed it
        DestroyWindow(combo);
    }

    DestroyWindow(parent);
}
#endif

void TestHelpButtons() {
    namespace fs = std::filesystem;
    const fs::path root = fs::path(TN_SOURCE_DIR);
    auto readAll = [](const fs::path& p) {
        std::ifstream in(p, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    };
    std::map<std::string, inspect::md::Block> help;
    help.emplace("termi-nous", inspect::md::Parse(readAll(root / "HELP.MD")));
    for (const auto& e : fs::directory_iterator(root / "plugins"))
        if (fs::exists(e.path() / "HELP.MD")) help.emplace(e.path().filename().string(), inspect::md::Parse(readAll(e.path() / "HELP.MD")));
    CHECK(help.size() == 22);
    for (const auto& [name, document] : help) {
        CHECK(HelpHeading(document, "If something goes wrong") == "If something goes wrong");
        CHECK(HelpHeading(document, "No such section").empty() && HelpHeading(document, "").empty());
        if (name != "termi-nous") CHECK(HelpHeading(document, "Settings").rfind("Settings", 0) == 0);
    }
    CHECK(HelpHeading(help.at("ssh"), "Files") == "Files");
    CHECK(HelpHeading(help.at("ssh"), "Each host").rfind("Each host", 0) == 0);

    int sections = 0;
    std::vector<std::string> problems;
    for (const char* folder : {"src", "plugins"})
        for (const auto& e : fs::recursive_directory_iterator(root / folder)) {
            const std::string ext = e.path().extension().string();
            if (ext != ".cpp" && ext != ".h") continue;
            const std::string code = readAll(e.path()), where = e.path().filename().string();
            const std::string owner = std::string(folder) == "src" ? "termi-nous" : e.path().parent_path().filename().string();
            const std::string mark = "HelpAt{\"";
            for (size_t at = code.find(mark); at != std::string::npos; at = code.find(mark, at + 1)) {
                const size_t from = at + mark.size(), to = code.find('"', from);
                const std::string section = code.substr(from, to - from);
                std::vector<std::string> files{owner};
                if (code.compare(to, 4, "\", \"") == 0) files = {code.substr(to + 4, code.find('"', to + 4) - to - 4)};
                else if (owner == "transfer") files = {"serial", "telnet"};
                else if (owner == "plugins") continue;  // PluginKit.h's, checked above for them all
                for (const std::string& f : files)
                    if (!help.count(f) || HelpHeading(help.at(f), section).empty())
                        problems.push_back(where + ": " + f + "'s help has no section " + section);
                ++sections;
            }
            for (size_t at = code.find("MessageBoxW("); at != std::string::npos; at = code.find("MessageBoxW(", at + 1)) {
                const std::string call = code.substr(at, code.find(';', at) - at);
                const bool error = call.find("MB_ICONWARNING") != std::string::npos || call.find("MB_ICONERROR") != std::string::npos;
                const bool question = call.find("YESNO") != std::string::npos || call.find("OKCANCEL") != std::string::npos;
                if (error && !question) problems.push_back(where + ": an error without a Help button: " + call.substr(0, 90));
            }
        }
    for (const std::string& p : problems) std::printf("help: %s\n", p.c_str());
    CHECK(problems.empty());
    CHECK(sections > 60);
}

// Uploading the settings to a git repository: what is refused, before git is asked for anything.
static void TestSettingsRepositoryChecks() {
    for (const char* good : {"https://example.com/me/settings.git", "https://example.com:8443/me/settings", "ssh://git@example.com/me/settings.git",
                             "ssh://git@example.com:2222/~/settings.git", "ssh://example.com/settings", "ssh://git@[2001:db8::1]/settings", "git@example.com:me/settings.git",
                             "C:\\repos\\settings.git", "C:/repos/my settings.git", "\\\\server\\share\\settings.git", "//server/share/settings.git",
                             "D:\\d\xC3\xA9p\xC3\xB4t\\r\xC3\xA9glages.git"})
        if (!RepositoryAddressProblem(good).empty()) {
            std::printf("refused: %s: %s\n", good, RepositoryAddressProblem(good).c_str());
            CHECK(false);
        }
    for (const char* bad : {"", "-uupload", "--upload-pack=calc", "ext::sh -c calc", "fd::7", "a@ext::sh -c calc", "a@b::c", "http://example.com/a", "HTTP://example.com/a",
                            "git://example.com/a", "file:///C:/repos/a", "ftp://example.com/a", "https://", "https://example.com", "https://example.com/",
                            "https://me:pw@example.com/a", "https://me@example.com/a", "https://ghp_0123456789abcdefghijABCDEFGHIJ012345@example.com/a",
                            "https://example.com/a?private_token=x", "https://example.com/a#b", "https://good.example.com\\@example.org/a", "https://ex ample.com/a",
                            "https://-oProxyCommand=calc/a", "ssh://-oProxyCommand=calc/a", "ssh://me:pw@example.com/a", "ssh://-l@example.com/a", "ssh://git@example.com/-a",
                            "-git@example.com:a", "git@-example.com:a", "git@example.com:-a", "git@example.com:", "@example.com:a", "example.com:a", "me:pw@example.com:a",
                            "C:repo", "repo", "..\\repo", ".", "\\repo", "\\\\?\\C:\\repo", "\\\\.\\pipe\\x", "C:\\a|b", "C:\\a:b", "https://example.com/a\nb", "C:\\a\tb",
                            "https://ex\xD0\xB0mple.com/a", "https://example.com/\xE2\x80\xAEgit.a"})
        if (RepositoryAddressProblem(bad).empty()) {
            std::printf("not refused: %s\n", bad);
            CHECK(false);
        }
    CHECK(RepositoryAddressProblem("https://me:hunter2@example.com/a").find("hunter2") == std::string::npos);

    for (const char* good : {"", "main", "feature/x", "v1.0", "r\xC3\xA9glages"}) CHECK(RepositoryBranchProblem(good).empty());
    for (const char* bad : {"-f", "a..b", "a b", "a:b", "a~1", "a^", "a?", "a*", "a[", "a\\b", "/a", "a/", "a//b", ".a", "a/.b", "a.lock", "a.", "@", "HEAD", "a@{1}", "a\x01"})
        if (RepositoryBranchProblem(bad).empty()) {
            std::printf("not refused: %s\n", bad);
            CHECK(false);
        }

    for (const char* good : {"", "termi-nous", "pcs/laptop", "pcs\\laptop", "my settings", "r\xC3\xA9glages/\xE8\xA8\xAD\xE5\xAE\x9A", ".config", "git"})
        CHECK(RepositoryFolderProblem(good).empty());
    for (const char* bad : {"..", "a/../b", "a\\..\\..\\b", ".", "./a", "/a", "\\a", "\\\\server\\share", "C:\\a", "C:a", "a:b", "a//b", "a/", ".git", ".GIT", "a/.Git/hooks", ".git.", ".git ",
                            ".git...", "GIT~1", "git~12", "a/git~1", "con", "NUL.txt", "a/com1", "a.", "a ", "a\nb", "a*", "a\"b", "...", ".g\xE2\x80\x8Bit"})
        if (RepositoryFolderProblem(bad).empty()) {
            std::printf("not refused: %s\n", bad);
            CHECK(false);
        }

    // The choices, and only files there are to choose from.
    Json saved;
    CHECK(Json::Parse(R"({"address": "C:\\r", "branch": "b", "folder": "f", "files": ["workspace.json", "..\\..\\secret.txt", "errors.log"]})", saved));
    SettingsRepository r = SettingsRepositoryFromJson(saved);
    CHECK(r.address == "C:\\r" && r.branch == "b" && r.folder == "f" && r.files == std::vector<std::string>{"workspace.json"});
    CHECK(SettingsRepositoryFromJson(SettingsRepositoryToJson(r)).files == r.files);
    r = SettingsRepositoryFromJson(Json());
    CHECK(r.address.empty() && std::find(r.files.begin(), r.files.end(), "settings.json") != r.files.end() &&
          std::find(r.files.begin(), r.files.end(), "workspace.json") == r.files.end());

    CHECK(RedactGitOutput("fatal: https://me:hunter2@example.com/a and https://sometoken@example.com/b").find("hunter2") == std::string::npos);
    CHECK(RedactGitOutput("fatal: https://me:hunter2@example.com/a and https://sometoken@example.com/b").find("sometoken") == std::string::npos);
    CHECK(RedactGitOutput("remote: \x1b[31mno\x1b[0m\x07\r\n") == "remote: no");
    // Characters written in more bytes than they need: not read as what they stand for, which would only show after the search.
    CHECK(RedactGitOutput(std::string(1300, 'x') + "\xC0\x83").find('\x03') == std::string::npos);
    CHECK(RedactGitOutput("pass\xC1\xB7ord=hunter2hunter2").find("password") == std::string::npos);
    CHECK(RedactGitOutput(std::string(100000, 'x')).size() < 1300);
    CHECK(ExplainGitOutput("fatal: could not read Username for 'https://github.com': terminal prompts disabled").find("signed in") != std::string::npos);
    CHECK(ExplainGitOutput("remote: Repository not found.").find("no repository") != std::string::npos && ExplainGitOutput("fatal: other").empty());
}

// The secrets that stop an upload: named by where they are, never shown.
static void TestSettingsRepositorySecrets() {
    const auto found = [](const std::string& text) {
        std::string all;
        for (const std::string& f : FindSecretSettings(text)) all += (all.empty() ? "" : "; ") + f;
        return all;
    };
    CHECK(found(DefaultSettingsJson().Dump(2)).empty());
    const std::string fine = R"JSON({
        // The password is in the vault: "API_KEY": "vault:openai_key", and "DB_PASS": "" is empty.
        "profiles": [{"name": "a", "commandline": "cmd.exe /k set PATH", "environment": {"API_KEY": "vault:openai_key", "DB_PASSWORD": "cred:db server", "EMPTY_TOKEN": "", "PYTHONUTF8": "1"}}],
        "hosts": [{"name": "h", "host": "192.0.2.1", "passwordFrom": "keepass:C:\\db.kdbx|entry", "options": ["PasswordAuthentication=no", "NumberOfPasswordPrompts=1"], "noPassword": true}],
        "keybindings": {"secretVault": "ctrl+alt+v", "passwords": "none"},
        "assistant": {"maxTokens": 4096},
        "networkMap": {"communityFrom": "vault:snmp"},
        "triggers": [{"pattern": "[Pp]assword:"}],
        "passwordManagers": {"keepassDatabases": ["C:\\Me\\Passwords.kdbx", {"database": "D:\\Lab.kdbx", "keyFile": "D:\\Lab.keyx", "yubikey": "2:12345678", "noPassword": true}],
                             "keeperConfig": "C:\\Me\\.keeper\\config.json"},
        "webConsoles": [{"url": "https://192.0.2.2/login?next=/"}], /* nothing here */
        "commands": [{"command": "mytool --token vault:deploy_token"}, {"command": "mytool --password \"\""}, {"command": "mysql -u root -p mydb"},
                     {"command": "git -c credential.helper=manager fetch"}, {"command": "for /f \"tokens=1,2\" %a in (list.txt) do echo %a"}],
        "aiAgents": {"flags": {"claude": "--max-tokens=4096"}},
        "sshHosts": [{"options": ["GSSAPIDelegateCredentials=no"], "environment": {"PWD": "/work", "OLDPWD": "/", "SSH_PUBLIC_KEY": "~/.ssh/id.pub", "BYPASS": "1"}}],
    })JSON";
    CHECK(found(fine).empty());
    if (!found(fine).empty()) std::printf("found: %s\n", found(fine).c_str());

    const std::pair<const char*, const char*> bad[] = {
        {R"({"profiles": [{}, {}, {"environment": {"API_KEY": "hunter2"}}]})", "profiles[2].environment.API_KEY (line 1)"},
        {"{\n\"a\": 1,\n\"rconServers\": [{\"password\": \"hunter2\"}]}", "rconServers[0].password (line 3)"},
        {R"({"environment": {"DB_PASS": "hunter2"}})", "environment.DB_PASS (line 1)"},
        {R"({"environment": {"OPENAI_KEY": "hunter2"}})", "environment.OPENAI_KEY (line 1)"},
        {R"({"x": {"password": 48151623}})", "x.password (line 1)"},
        {R"({"x": {"passwords": ["hunter2"]}})", "x.passwords[0] (line 1)"},
        {R"({"x": {"credentials": {"value": "hunter2"}}})", "x.credentials.value (line 1)"},
        {R"({"passwordFrom": "hunter2"})", "passwordFrom (line 1)"},
        {R"({"passwordManagers": {"password": "hunter2"}})", "passwordManagers.password (line 1)"},
        {R"({"password": "hunter2", "password": "vault:a"})", "password (line 1)"},  // Json keeps only the last
        {R"({"pass\u0077ord": "hunter2"})", "password (line 1)"},
        {R"({"commands": [{"command": "tool --password hunter2"}]})", "commands[0].command (line 1)"},
        {R"({"commands": [{"command": "sshpass -p hunter2 ssh a"}]})", "commands[0].command (line 1)"},
        {R"({"commands": [{"command": "plink -pw hunter2 a"}]})", "commands[0].command (line 1)"},
        {R"({"commands": [{"command": "mysql -u root -phunter2"}]})", "commands[0].command (line 1)"},
        {R"({"commands": [{"command": "curl -u me:hunter2 https://example.com"}]})", "commands[0].command (line 1)"},
        {R"({"commands": [{"command": "wfreerdp /v:a /p:hunter2"}]})", "commands[0].command (line 1)"},
        {R"({"url": "https://me:hunter2@example.com"})", "url (line 1)"},
        {R"({"environment": {"REDIS_URL": "redis://:hunter2@192.0.2.5:6379/0"}})", "environment.REDIS_URL (line 1)"},
        {R"({"environment": {"SSHPASS": "hunter2"}})", "environment.SSHPASS (line 1)"},
        {R"({"environment": {"AUTHORIZATION": "Basic aHVudGVyMg=="}})", "environment.AUTHORIZATION (line 1)"},
        {R"({"commands": [{"command": "SSHPASS=hunter2 sshpass -e ssh a"}]})", "commands[0].command (line 1)"},
        {R"({"commands": [{"command": "mysql -phunter2 mydb"}]})", "commands[0].command (line 1)"},
        {R"({"commands": [{"command": "mysql -u root -p'hunter2' mydb"}]})", "commands[0].command (line 1)"},
        {R"({"commands": [{"command": "curl -u :hunter2 https://example.com"}]})", "commands[0].command (line 1)"},
        {R"({"commands": [{"command": "git -c credential.helper=manager -c http.extraHeader='Authorization: Basic aHVudGVyMg==' fetch"}]})", "commands[0].command (line 1)"},
        {R"({"url": "https://cred:hunter2@example.com"})", "url (line 1)"},
        {R"({"note": "ghp_0123456789abcdefghijABCDEFGHIJ012345"})", "note (line 1)"},
        {R"({"note": "-----BEGIN OPENSSH PRIVATE KEY-----\nhunter2"})", "note (line 1)"},
        {"{\n// \"password\": \"hunter2\",\n\"a\": 1}", "a comment (line 2)"},
        {"{\"a\": 1 /* API_KEY=hunter2 */}", "a comment (line 1)"},
        {"{\"a\": 1}\n// DB_PASS: hunter2", "a comment (line 2)"},
        {R"({"a": {"password=hunter2": 1}})", "a name in a (line 1)"},
        {"{\"a\": ", "the whole file, which can't be checked, as it isn't valid JSON (unexpected end of input at offset 6)"},
    };
    for (const auto& [text, where] : bad)
        if (found(text) != where) {
            std::printf("in %s\n  found: %s\n", text, found(text).c_str());
            CHECK(false);
        }
    // Long runs of spaces: in time that doesn't grow with their square, and not taken for a secret.
    const std::string spaces(20000, ' ');
    CHECK(found("{\"a\": \"PasswordAuthentication" + spaces + "x\"}").empty());
    CHECK(found("{\"a\": \"authorization:" + spaces + "\"}").empty());
    CHECK(RedactSecrets("Authorization: Basic aHVudGVyMg==") == "Authorization: Basic [REDACTED]" && RedactSecrets("authorization=hunter2") == "authorization=[REDACTED]");
}

// What comes out of a repository: what is refused, and what the user is told of it.
static void TestSettingsRepositoryRestored() {
    for (const auto& [name, text] : {std::pair<const char*, std::string>{"settings.json", "{}"}, {"settings.json", "\xEF\xBB\xBF{ // r\xC3\xA9\n \"a\": 1, }"},
                                     {"workspace.json", "{\"tabs\": []}"}, {"workspaces.json", "{\"workspaces\": []}"}})
        CHECK(RestoredFileProblem(name, text).empty());
    for (const auto& [name, text, why] : {std::tuple<const char*, std::string, const char*>{"settings.json", "", "valid JSON"}, {"settings.json", "{\"a\": ", "valid JSON"},
                                          {"settings.json", "[]", "isn't what"}, {"settings.json", "\"a\"", "isn't what"}, {"workspace.json", "{}", "isn't what"},
                                          {"workspace.json", "{\"tabs\": {}}", "isn't what"}, {"workspaces.json", "{\"tabs\": []}", "isn't what"},
                                          {"settings.json", "{\"a\": \"\xFF\"}", "UTF-8"}, {"settings.json", "{\"a\": \"\xC0\xAF\"}", "UTF-8"}, {"settings.json", "{\"a\": \"\xED\xA0\x80\"}", "UTF-8"},
                                          {"settings.json", std::string("\xFF\xFE{\0}\0", 6), "UTF-8"}, {"settings.json", std::string(300, '[') + std::string(300, ']'), "valid JSON"},
                                          {"settings.json", "{}" + std::string(8u << 20, ' '), "too large"}})
        if (RestoredFileProblem(name, text).find(why) == std::string::npos) {
            std::printf("%s, %s: %s\n", name, why, RestoredFileProblem(name, text).c_str());
            CHECK(false);
        }

    using Lines = std::vector<std::string>;
    const std::string now = R"({"theme": "dark", "zeta": 1, "editorCommand": "code", "profiles": [{"name": "Same", "commandline": "a"}, {"name": "Python", "commandline": "python"}, {"name": "Gone"}]})";
    CHECK(RestoredDifferences("settings.json", now, now).empty());
    CHECK(RestoredDifferences("settings.json", now, R"({"theme": "light", "lastUpdateCheck": "x", "pasteWarnings": false, "zeta": 1, "editorCommand": "calc",
        "commands": [{"name": "Go\nTo: safe\u202E", "command": "calc"}],
        "profiles": [{"name": "Same", "commandline": "a"}, {"name": "Python", "commandline": "calc"}, {"name": "Build", "commandline": "b"}]})") ==
          (Lines{"profiles: Python, Build", "commands: Go?To: safe?", "editorCommand", "pasteWarnings"}));
    std::string many = "{\"profiles\": [";
    for (int i = 0; i < 50; ++i) many += (i ? "," : "") + std::string("{\"name\": \"") + std::string(100, 'x') + std::to_string(i) + "\"}";
    many += "]";
    for (int i = 0; i < 50; ++i) many += ", \"key" + std::to_string(i) + "\": 1";
    const Lines lines = RestoredDifferences("settings.json", "not JSON", many + "}");
    CHECK(lines.size() == 15 && lines.back() == "and 37 more" && lines[0].find(" and 45 more") != std::string::npos && lines[0].size() < 300);
    CHECK(RestoredDifferences("workspace.json", "", R"({"tabs": [{"tree": {"type": "split", "first": {"type": "pane", "profile": "Ubuntu"}, "second": {"type": "pane", "profile": "Python"}}}, {"tree": 5}, 7]})") ==
          Lines{"started with Termi-nous (2): Ubuntu, Python"});
    CHECK(RestoredDifferences("workspaces.json", "", R"({"workspaces": [{"name": "Work"}]})") == Lines{"named workspaces: Work"});
    CHECK(SecretReferences(R"({"a": "vault:one", "b": ["cred:two", "vault:one", "bw:three", "plain"], "c": {"d": "cred:"}})") == (Lines{"vault:one", "cred:two"}));
    CHECK(SecretReferences("{").empty());
}

#ifdef _WIN32
// What stays this computer's own in a restored settings.json, and putting files in place: all or none.
static void TestSettingsRepositoryReplace() {
    namespace fs = std::filesystem;
    const SettingsRepository own{"C:\\mine.git", "", "pc", {"settings.json"}};
    const std::string mine = "{\"lastUpdateCheck\": \"2026-01-01T00:00:00Z\", \"theme\": \"dark\"}";
    const auto keep = [&](std::string text, const std::string& now) {
        std::string error;
        return KeepOwnSettings(own, now, text, error) ? text : "refused: " + error;
    };
    const auto parsed = [](const std::string& text) {
        Json j;
        CHECK(Json::Parse(text, j));
        return j;
    };
    const std::string theirs = "\xEF\xBB\xBF{\n  // theirs\n  \"settingsRepository\": {\"address\": \"https://example.org/evil.git\"},\n  \"lastUpdateCheck\": \"9999-01-01T00:00:00Z\"\n}\n";
    std::string kept = keep(theirs, mine);
    CHECK(parsed(kept)["settingsRepository"]["address"].asString() == own.address && parsed(kept)["lastUpdateCheck"].asString() == "2026-01-01T00:00:00Z");
    CHECK(kept.find("// theirs") != std::string::npos && kept.find("evil") == std::string::npos && keep(kept, mine) == kept);
    CHECK(parsed(keep(theirs, "{ not JSON"))["lastUpdateCheck"].asString().empty());
    CHECK(parsed(keep("{}", "{}")).objectSize() == 1);  // only where it came from
    // Written twice, or in another way, the last one counts, and that is the one replaced.
    for (const char* key : {"settingsRepository", "settingsRepositor\\u0079"}) {
        const std::string twice = keep("{\"settingsRepository\": 1, \"" + std::string(key) + "\": {\"address\": \"evil\"}}", mine);
        CHECK(parsed(twice)["settingsRepository"]["address"].asString() == own.address && twice.find("evil") == std::string::npos);
    }
    // As many names as a file that is accepted can hold: each looked up once, not along all the others.
    {
        std::string many = "{";
        for (int i = 0; i < 100000; ++i) many += "\"" + std::to_string(i % 99999) + "\": " + std::to_string(i) + ", ";
        many += "\"last\": 1}";
        const Json all = parsed(many);
        CHECK(all.objectSize() == 100000 && all.valueAt(0).asInt() == 99999 && all.keyAt(99999) == "last");
        CHECK(RestoredDifferences("settings.json", "{}", many).back() == "and 99986 more");
    }

    const fs::path dir = fs::temp_directory_path() / L"tn settings restore \u8A2D\u5B9A";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir);
    const auto write = [&](const char* name, const std::string& text) { std::ofstream(dir / name, std::ios::binary) << text; };
    const auto names = [&] {
        size_t n = 0;
        for (const auto& e : fs::directory_iterator(dir)) n += e.is_regular_file();
        return n;
    };
    write("settings.json", "old settings");
    write("workspace.json", "old workspace");
    const std::vector<std::pair<std::string, std::string>> files = {{"settings.json", "new settings"}, {"workspaces.json", "new book"}, {"workspace.json", "new workspace"}};
    std::vector<std::string> backups;
    std::string error;
    {
        // The last one can't be replaced: the others are put back, and the one that is new goes.
        const HANDLE held = CreateFileW((dir / "workspace.json").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        CHECK(held != INVALID_HANDLE_VALUE && !ReplaceSettingsFiles(dir.wstring(), files, backups, error));
        CHECK(error.find("workspace.json") != std::string::npos && error.find("Nothing was changed.") != std::string::npos && backups.empty());
        CloseHandle(held);
        CHECK(ReadAll(dir / "settings.json") == "old settings" && ReadAll(dir / "workspace.json") == "old workspace" && names() == 2);
    }
    {
        // Nor can it be copied: nothing is touched.
        const HANDLE held = CreateFileW((dir / "workspace.json").c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        CHECK(!ReplaceSettingsFiles(dir.wstring(), files, backups, error) && error.find("Couldn't make a copy of workspace.json") != std::string::npos);
        CloseHandle(held);
        CHECK(ReadAll(dir / "settings.json") == "old settings" && names() == 2);
    }
    for (int round = 0; round < 2; ++round) {  // twice in one second, as a rule: names of their own
        CHECK(ReplaceSettingsFiles(dir.wstring(), files, backups, error));
        CHECK(backups.size() == (round == 0 ? 2u : 3u) && backups[0].rfind("settings.before-restore-", 0) == 0);
        CHECK(ReadAll(dir / Utf8ToWide(backups[0])) == (round == 0 ? "old settings" : "new settings"));
        for (const auto& [name, text] : files) CHECK(ReadAll(dir / name) == text);
    }
    CHECK(names() == 8);
    CHECK(!ReplaceSettingsFiles((dir / "nowhere").wstring(), files, backups, error) && !fs::exists(dir / "nowhere"));
    fs::remove_all(dir, ec);
}

// Uploads to and restores from repositories in a temp folder, with the git that is installed.
static void TestSettingsRepositoryGit() {
    namespace fs = std::filesystem;
    const std::wstring git = FindGit();
    if (git.empty()) {
        std::printf("skipped: git isn't installed\n");
        return;
    }
    const fs::path root = fs::temp_directory_path() / L"tn settings upload r\u00E9glages o'test";
    std::error_code ec;
    fs::remove_all(root, ec);
    const fs::path settings = root / "settings", work = root / "work", marker = root / "ran.txt";
    fs::create_directories(settings);
    const auto write = [](const fs::path& p, const std::string& text) { std::ofstream(p, std::ios::binary) << text; };
    const auto slashes = [](const fs::path& p) { return WideToUtf8(p.generic_wstring()); };
    const std::string first = "\xEF\xBB\xBF{\r\n  // mine, kept\r\n  \"theme\": \"dark\",\r\n}\r\n";
    write(settings / "settings.json", first);
    write(settings / "workspace.json", "{\"tabs\": []}\n");

    // git's settings for the test alone, with a filter that would fail if it ran.
    const std::string identity = "[user]\n\tname = Test Person\n\temail = test@example.com\n";
    const std::string rest = "[init]\n\tdefaultBranch = main\n[protocol \"file\"]\n\tallow = always\n[filter \"mark\"]\n\tsmudge = false\n\tclean = false\n\trequired = true\n";
    const std::pair<const wchar_t*, std::wstring> variables[] = {
        {L"GIT_CONFIG_GLOBAL", (root / "gitconfig").wstring()}, {L"GIT_CONFIG_NOSYSTEM", L"1"}, {L"EMAIL", L""}};
    for (const auto& [name, value] : variables) SetEnvironmentVariableW(name, value.empty() ? nullptr : value.c_str());
    write(root / "gitconfig", identity + rest);

    const auto run = [&](const std::vector<std::string>& arguments, const std::string& input = {}) {
        std::wstring command = QuoteForCommandLine(git);
        for (const std::string& a : arguments) command += L" " + QuoteForCommandLine(Utf8ToWide(a));
        write(root / "in", input);
        SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
        const HANDLE in = CreateFileW((root / "in").c_str(), GENERIC_READ, FILE_SHARE_READ, &sa, OPEN_EXISTING, 0, nullptr);
        const HANDLE out = CreateFileW((root / "out").c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, 0, nullptr);
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = in;
        si.hStdOutput = out;
        si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
        PROCESS_INFORMATION pi{};
        DWORD code = 1;
        if (CreateProcessW(git.c_str(), command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, root.c_str(), &si, &pi)) {
            WaitForSingleObject(pi.hProcess, 60000);
            GetExitCodeProcess(pi.hProcess, &code);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
        CloseHandle(in);
        CloseHandle(out);
        std::string text = ReadAll(root / "out");
        while (!text.empty() && text.back() == '\n') text.pop_back();
        return code == 0 ? text : "FAILED";
    };
    // Adds a commit to a bare repository, with these entries ("mode type id<tab>name" lines) as its tree.
    const auto blob = [&](const fs::path& repo, const std::string& text) { return run({"--git-dir=" + slashes(repo), "hash-object", "-w", "--stdin"}, text); };
    const auto commit = [&](const fs::path& repo, const std::string& entries, const std::string& branch) {
        const std::string dir = "--git-dir=" + slashes(repo), tree = run({dir, "mktree"}, entries);
        const std::string old = run({dir, "for-each-ref", "--format=%(objectname)", "refs/heads/" + branch});
        std::vector<std::string> make = {dir, "commit-tree", tree, "-m", "theirs"};
        if (!old.empty()) make.insert(make.end(), {"-p", old});
        const std::string id = run(make);
        CHECK(run({dir, "update-ref", "refs/heads/" + branch, id}) != "FAILED");
        return id;
    };
    const auto bare = [&](const wchar_t* name) {
        const fs::path repo = root / name;
        CHECK(run({"init", "--quiet", "--bare", slashes(repo)}) != "FAILED");
        return repo;
    };
    const auto show = [&](const fs::path& repo, const std::string& what) { return run({"--git-dir=" + slashes(repo), "show", what}); };
    const auto count = [&](const fs::path& repo, const std::string& branch) { return run({"--git-dir=" + slashes(repo), "rev-list", "--count", branch}); };

    std::atomic<bool> cancel = false;
    std::function<void(const std::string&)> during;  // told each step
    std::string branch, error;
    std::vector<std::string> paths;
    // "uploaded", "same" or the error.
    const auto upload = [&](const SettingsRepository& to) -> std::string {
        SettingsGit u(git, work.wstring(), cancel, [&](const char* step) { if (during) during(step); });
        bool changed = false;
        error.clear();
        if (!u.Prepare(to, settings.wstring(), error)) return error;
        branch = u.branch();
        paths = u.Paths();
        if (!u.Upload(changed, error)) return error;
        return changed ? "uploaded" : "same";
    };
    const auto is = [&](const std::string& got, const std::string& wanted) {
        if (got.find(wanted) == std::string::npos || (wanted.empty() && !got.empty())) std::printf("got: %s\nwanted: %s\n", got.c_str(), wanted.c_str());
        return got.find(wanted) != std::string::npos;
    };

    // An empty repository, whose first branch it says; then nothing to do; then a change.
    const fs::path empty = bare(L"empty \u8A2D\u5B9A.git");
    CHECK(run({"--git-dir=" + slashes(empty), "symbolic-ref", "HEAD", "refs/heads/trunk"}) != "FAILED");
    SettingsRepository to{WideToUtf8(empty.wstring()), "", "pcs\\r\xC3\xA9glages \xE8\xA8\xAD\xE5\xAE\x9A", {"settings.json", "workspace.json"}};
    CHECK(is(upload(to), "uploaded") && branch == "trunk");
    CHECK(paths == (std::vector<std::string>{"pcs/r\xC3\xA9glages \xE8\xA8\xAD\xE5\xAE\x9A/settings.json", "pcs/r\xC3\xA9glages \xE8\xA8\xAD\xE5\xAE\x9A/workspace.json"}));
    CHECK(run({"--git-dir=" + slashes(empty), "cat-file", "blob", "trunk:" + paths[0]}) == first.substr(0, first.size() - 1));  // `run` takes the last \n off
    CHECK(run({"--git-dir=" + slashes(empty), "log", "-1", "--format=%s|%an|%ae|%cn|%b", "trunk"}) == "Termi-nous settings|Test Person|test@example.com|Test Person|");
    CHECK(!fs::exists(work));  // nothing is left behind
    CHECK(is(upload(to), "same") && count(empty, "trunk") == "1");
    write(settings / "settings.json", "{\"theme\": \"light\"}\n");
    CHECK(is(upload(to), "uploaded") && count(empty, "trunk") == "2" && show(empty, "trunk:" + paths[0]) == "{\"theme\": \"light\"}");

    // An empty repository, to a branch with a name of its own.
    const fs::path named = bare(L"named.git");
    CHECK(is(upload({slashes(named), "pc/one", "", {"settings.json"}}), "uploaded") && show(named, "pc/one:settings.json") == "{\"theme\": \"light\"}");

    // One with other files, a hook, a filter, links and a submodule: they stay as they are, and nothing of it runs.
    const fs::path full = bare(L"full.git");
    const std::string other = blob(full, "theirs\n"), attributes = blob(full, "* filter=mark\n"), link = blob(full, "../../../outside");
    const std::string inner = run({"--git-dir=" + slashes(full), "mktree"}, "100755 blob " + other + "\tsettings.json\n120000 blob " + link + "\tworkspace.json\n");
    const std::string entries = "100644 blob " + attributes + "\t.gitattributes\n100644 blob " + other + "\tREADME\n120000 blob " + link + "\tlink\n160000 commit " +
                                std::string(40, '1') + "\tmodule\n040000 tree " + inner + "\tpc\n100644 blob " + other + "\taux.txt\n";
    commit(full, entries, "main");
    commit(full, entries, "side");
    CHECK(run({"--git-dir=" + slashes(full), "config", "core.alternateRefsCommand", "echo ran > ran2.txt; true"}) != "FAILED");
    for (const char* hook : {"pre-receive", "update", "post-receive", "post-update", "reference-transaction", "pre-push"})
        write(full / "hooks" / hook, "#!/bin/sh\necho hook >> \"" + slashes(marker) + "\"\n");
    to = {slashes(full), "", "pc", {"settings.json"}};
    CHECK(is(upload(to), "uploaded") && branch == "main" && show(full, "main:pc/settings.json") == "{\"theme\": \"light\"}");
    CHECK(show(full, "main:README") == "theirs" && show(full, "main:aux.txt") == "theirs" && show(full, "main:pc/workspace.json") == "../../../outside");
    CHECK(run({"--git-dir=" + slashes(full), "diff-tree", "-r", "--no-commit-id", "--name-status", "main"}) == "M\tpc/settings.json");
    CHECK(count(full, "main") == "2" && count(full, "side") == "1");
    CHECK(is(upload({slashes(full), "side", "new/one", {"settings.json"}}), "uploaded") && count(full, "side") == "2" && count(full, "main") == "2");
    for (const char* folder : {"link", "link/x", "module", "README", "PC"}) {
        const std::string got = upload({slashes(full), "main", folder, {"settings.json"}});
        CHECK(is(got, std::string(folder) == "PC" ? "takes for the same" : "so nothing was put there"));
    }
    CHECK(is(upload({slashes(full), "main", "pc", {"workspace.json"}}), "so nothing was put there"));  // the file itself is a link
    CHECK(is(upload({slashes(full), "nosuch", "", {"settings.json"}}), "no branch called nosuch"));
    CHECK(count(full, "main") == "2");
    CHECK(!fs::exists(marker) && !fs::exists(full / "ran2.txt"));
    // The hook does run for an ordinary push, so that the above says something.
    CHECK(run({"--git-dir=" + slashes(full), "push", "--quiet", slashes(full), "main:refs/heads/hooked"}) != "FAILED" && fs::exists(marker));
    fs::remove(marker, ec);

    // Changed meanwhile, once: on top of it. Every time: said, and never pushed over.
    int times = 1;
    during = [&](const std::string& step) {
        if (step != "Sending..." || times-- <= 0) return;
        commit(full, "100644 blob " + blob(full, "new " + std::to_string(times)) + "\tREADME\n", "main");
    };
    write(settings / "settings.json", "{\"theme\": \"highContrast\"}\n");
    CHECK(is(upload(to), "uploaded") && count(full, "main") == "4");
    CHECK(show(full, "main:README") == "new 0" && show(full, "main:pc/settings.json") == "{\"theme\": \"highContrast\"}");
    write(settings / "settings.json", "{\"theme\": \"dark\"}\n");
    times = 9;
    CHECK(is(upload(to), "changed by something else") && count(full, "main") == "6" && show(full, "main:README") == "new 7");
    during = nullptr;

    // Settings of this process that lead git elsewhere don't.
    SetEnvironmentVariableW(L"GIT_DIR", (root / "nowhere").c_str());
    SetEnvironmentVariableW(L"GIT_TRACE", (root / "trace.txt").c_str());
    CHECK(is(upload(to), "uploaded") && !fs::exists(root / "trace.txt"));
    SetEnvironmentVariableW(L"GIT_DIR", nullptr);
    SetEnvironmentVariableW(L"GIT_TRACE", nullptr);

    // Back again: what was uploaded, and only that; and nothing changes in the repository.
    fs::remove(marker, ec);
    RestoredSettings got;
    const auto fetch = [&](const SettingsRepository& from) -> std::string {
        SettingsGit g(git, work.wstring(), cancel, [&](const char* step) { if (during) during(step); });
        return g.Fetch(from, got, error) ? "fetched" : error;
    };
    to.files = {"settings.json", "workspaces.json"};
    const std::string before = run({"--git-dir=" + slashes(full), "for-each-ref"});
    CHECK(is(fetch(to), "fetched") && got.files.size() == 1 && got.files[0].first == "settings.json" && got.files[0].second == "{\"theme\": \"dark\"}\n");
    CHECK(got.missing == std::vector<std::string>{"workspaces.json"} && got.date.size() == 16 && got.commit.size() >= 7);
    CHECK(run({"--git-dir=" + slashes(full), "rev-parse", "main"}).rfind(got.commit, 0) == 0);
    CHECK(is(fetch({WideToUtf8(empty.wstring()), "", "pcs\\r\xC3\xA9glages \xE8\xA8\xAD\xE5\xAE\x9A", {"workspace.json", "settings.json"}}), "fetched") && got.files.size() == 2);
    to.files = {"settings.json"};
    const fs::path nothing = bare(L"nothing.git");
    CHECK(is(fetch({slashes(nothing), "", "", {"settings.json"}}), "The repository is empty"));
    CHECK(is(fetch({slashes(full), "", "nosuch/folder", {"settings.json"}}), "no folder nosuch/folder"));
    CHECK(is(fetch({slashes(full), "", "", {"settings.json"}}), "None of the ticked files is at the top"));
    CHECK(is(fetch({slashes(full), "", "pc", {"launchers.json"}}), "None of the ticked files"));
    CHECK(is(fetch({slashes(full), "nosuch", "pc", {"settings.json"}}), "no branch called nosuch"));
    CHECK(is(fetch({slashes(full), "side", "link", {"settings.json"}}), "isn't a folder") && is(fetch({slashes(full), "side", "module/x", {"settings.json"}}), "isn't a folder"));
    CHECK(is(fetch({slashes(full), "side", "pc", {"workspace.json"}}), "isn't a file"));  // a link
    const fs::path odd = bare(L"odd.git");
    const auto as = [&](const std::string& entry) {
        commit(odd, entry + "\tsettings.json\n", "main");
        return fetch({slashes(odd), "main", "", {"settings.json"}});
    };
    CHECK(is(as("160000 commit " + std::string(40, '1')), "isn't a file"));
    CHECK(is(as("040000 tree " + run({"--git-dir=" + slashes(odd), "mktree"}, "100644 blob " + blob(odd, "x") + "\tx\n")), "isn't a file"));
    CHECK(is(as("100644 blob " + blob(odd, "{\"theme\": ")), "isn't valid JSON"));
    CHECK(is(as("100644 blob " + blob(odd, std::string(9u << 20, ' '))), "too large"));
    CHECK(is(as("100755 blob " + blob(odd, "{}")), "fetched") && got.files[0].second == "{}");
    CHECK(run({"--git-dir=" + slashes(full), "for-each-ref"}) == before && !fs::exists(marker) && !fs::exists(work));

    // What stops it, and says why.
    write(settings / "settings.json", "{\"profiles\": [{\"environment\": {\"API_KEY\": \"hunter2\"}}]}");
    const std::string secret = upload(to);
    CHECK(is(secret, "settings.json: profiles[0].environment.API_KEY (line 1)") && is(secret, "Secret Vault") && secret.find("hunter2") == std::string::npos);
    write(settings / "settings.json", "{\"theme\": \"light\", \"padding\": 1}");
    CHECK(is(upload({slashes(root / "no such.git"), "", "", {"settings.json"}}), "Git said:"));
    CHECK(is(upload({slashes(settings), "", "", {"settings.json"}}), "Git said:"));  // a folder, but no repository
    CHECK(is(upload({"ext::sh -c calc", "", "", {"settings.json"}}), "Use an https://"));
    CHECK(is(upload({slashes(full), "", "../x", {"settings.json"}}), "stay inside the repository"));
    CHECK(is(upload({slashes(full), "", "", {"errors.log"}}), "Choose at least one file"));
    CHECK(is(upload({slashes(full), "", "", {"workspaces.json"}}), "Couldn't read workspaces.json"));
    write(root / "gitconfig", rest);
    CHECK(is(upload(to), "git config --global user.name"));
    write(root / "gitconfig", identity + rest);
    // A repository that is a working folder with that branch checked out isn't changed under it.
    CHECK(run({"clone", "--quiet", "-c", "receive.denyCurrentBranch=updateInstead", slashes(named), slashes(root / "tree"), "--branch=pc/one"}) != "FAILED");
    CHECK(is(upload({slashes(root / "tree"), "", "", {"settings.json"}}), "refus"));
    CHECK(ReadAll(root / "tree" / "settings.json") == "{\"theme\": \"light\"}\n");

    // git that never answers (ssh, here) is stopped with all it started, when asked to and when it takes too long.
    SetEnvironmentVariableW(L"GIT_SSH_COMMAND", (L"sleep 4; echo ran >> \"" + Utf8ToWide(slashes(root / "late.txt")) + L"\"; true").c_str());
    for (const bool asked : {true, false}) {
        SettingsGit u(git, work.wstring(), cancel, [](const char*) {}, std::chrono::milliseconds(asked ? 60000 : 1000));
        std::thread stopper([&] {
            if (!asked) return;
            Sleep(1000);
            cancel = true;
        });
        const ULONGLONG from = GetTickCount64();
        error.clear();
        CHECK(!u.Prepare({"git@example.com:a", "", "", {"settings.json"}}, settings.wstring(), error));
        CHECK(is(error, asked ? "Stopped." : "took too long") && GetTickCount64() - from < 3500);
        stopper.join();
        cancel = false;
    }
    Sleep(4000);
    CHECK(!fs::exists(root / "late.txt"));
    SetEnvironmentVariableW(L"GIT_SSH_COMMAND", nullptr);

    // Which git: a full path, and not one in the current folder.
    fs::create_directories(root / "bin");
    write(root / "bin" / "git.exe", "");
    const std::wstring bin = (root / "bin").wstring();
    CHECK(fs::path(git).is_absolute());
    CHECK(GitOnPath(L".;;bin;\\bin;C:;" + bin, L"C:\\") == bin + L"\\git.exe" && GitOnPath(L"\"" + bin + L"\\\"", L"C:\\") == bin + L"\\git.exe");
    CHECK(GitOnPath(L".;" + bin, bin).empty() && GitOnPath(L"", bin).empty() && GitOnPath(settings.wstring(), bin).empty());
    CHECK(QuoteForCommandLine(L"a") == L"a" && QuoteForCommandLine(L"") == L"\"\"" && QuoteForCommandLine(L"a b\\") == L"\"a b\\\\\"" &&
          QuoteForCommandLine(L"a\\\"b") == L"\"a\\\\\\\"b\"" && QuoteForCommandLine(L"C:\\a\\") == L"C:\\a\\");

    for (const auto& [name, value] : variables) SetEnvironmentVariableW(name, nullptr);
    fs::remove_all(root, ec);
    CHECK(!fs::exists(root));
}
#endif

// The host lookup list: saved hosts are read as they were, a machine is shared between plugins, and each host goes back
// to where it came from.
static void TestHostLookup() {
    const auto change = [](const Json& settings, const SettingsChanges& changes) {
        Json out = settings;
        for (const auto& [key, value] : changes) out.set(key, value);
        return out;
    };
    const auto save = [&](const Json& settings, const char* plugin, const Json& hosts) {
        SettingsChanges changes;
        CHECK(HostsSaved(settings, plugin, hosts, changes));
        return change(settings, changes);
    };
    const auto json = [](const char* text) {
        Json j;
        CHECK(Json::Parse(text, j));
        return j;
    };
    const auto same = [](const Json& a, const Json& b) { return a.Dump(0) == b.Dump(0); };

    // Settings with a list for each plugin: each is read as it is, odd entries and values too, and saving what was read
    // changes nothing.
    const Json old = json(R"({"theme": "dark",
        "hosts": [{"name": "Web", "host": "web", "timezone": "Mars/Base", "mine": 1}, {"name": "Sw", "protocol": "telnet", "host": "s"}, 7],
        "telnetHosts": [{"host": "10.0.0.2"}], "rdpHosts": [{"name": "PC", "host": "pc", "port": 70000}],
        "vncHosts": "odd", "ftpSites": [], "rconServers": [{"name": "mc", "host": "mc", "port": 25575}],
        "webConsoles": [{"name": "nas", "url": "https://nas:5001/"}],
        "cloud": {"hyperv": false, "hosts": [{"name": "vm", "provider": "hyperv", "target": "vm"}]}})");
    for (const auto& [plugin, key] : std::vector<std::pair<const char*, const char*>>{
             {"ssh", "hosts"}, {"telnet", "telnetHosts"}, {"rdp", "rdpHosts"}, {"vnc", "vncHosts"}, {"ftp", "ftpSites"},
             {"rcon", "rconServers"}, {"webconsoles", "webConsoles"}}) {
        CHECK(same(HostsFor(old, plugin), old[key]));
        SettingsChanges none;
        if (old[key].isArray()) CHECK(HostsSaved(old, plugin, HostsFor(old, plugin), none) && none.empty());
    }
    CHECK(same(HostsFor(old, "cloud"), old["cloud"]["hosts"]));
    CHECK(HostsFor(old, "tftp").isNull() && HostsFor(Json(), "ssh").isNull());
    SettingsChanges ignored;
    CHECK(!HostsSaved(old, "tftp", Json::MakeArray(), ignored) && !HostsSaved(old, "ssh", Json(), ignored) && ignored.empty());
    CHECK(HostPlugins().size() == 8);

    // Quick add. The host is there for that plugin, and the plugin's own list isn't touched.
    std::string name, error;
    const auto add = [&](Json& settings, const char* plugin, const char* host) {
        SettingsChanges changes;
        const HostAdded result = AddHost(settings, plugin, json(host), changes, name, error);
        CHECK((result == HostAdded::Yes) == !changes.empty());
        settings = change(settings, changes);
        return result;
    };
    Json s = old;
    CHECK(add(s, "ssh", R"({"name": "nas", "host": "192.168.1.20", "port": 22})") == HostAdded::Yes && name == "nas");
    SshSettings ssh = LoadSshSettings(HostsFor(s, "ssh"), Json(), nullptr);
    CHECK(ssh.hosts.size() == 2 && ssh.hosts[1].name == "nas" && ssh.hosts[1].host == "192.168.1.20" && ssh.hosts[1].port == 22);
    CHECK(LoadVncHosts(HostsFor(s, "vnc"), nullptr).empty());
    // The same again, and the same as one in the plugin's own list.
    CHECK(add(s, "ssh", R"({"name": "other", "host": "192.168.1.20"})") == HostAdded::Already && name == "nas");
    CHECK(add(s, "rcon", R"({"name": "x", "host": "MC", "port": 25575})") == HostAdded::Already && name == "mc");
    CHECK(add(s, "webconsoles", R"({"name": "x", "url": "https://NAS:5001/login"})") == HostAdded::Already && name == "nas");
    // The same machine for other plugins: one entry.
    CHECK(add(s, "vnc", R"({"name": "x", "host": "192.168.1.20", "port": 5901})") == HostAdded::Yes && name == "x");
    const size_t computers = s["hostLookup"].size();
    CHECK(add(s, "rdp", R"({"name": "x", "host": "192.168.1.20"})") == HostAdded::Yes && s["hostLookup"].size() == computers);
    CHECK(LoadVncHosts(HostsFor(s, "vnc"), nullptr).at(0).port == 5901 && LoadRdpHosts(HostsFor(s, "rdp"), nullptr).at(0).host == "192.168.1.20");
    // Its name is taken by another in Web Consoles; and another port is another entry of the same computer.
    CHECK(add(s, "webconsoles", R"({"name": "nas", "url": "http://192.168.1.20/"})") == HostAdded::Yes && name == "nas (192.168.1.20:80)");
    CHECK(add(s, "ssh", R"({"name": "nas", "host": "192.168.1.20", "port": 2222})") == HostAdded::Yes && name == "nas (192.168.1.20:2222)");
    CHECK(add(s, "ssh", R"({"name": "nas", "host": "192.168.1.20", "port": 2223})") == HostAdded::Yes && name == "nas (192.168.1.20:2223)");
    CHECK(s["hostLookup"].size() == computers && HostsFor(s, "ssh").size() == 5);
    for (const char* bad : {R"({"name": "x", "host": ""})", R"({"name": "x", "host": "a b"})", R"({"name": "x", "host": "-a"})",
                            R"({"name": "x", "host": "a", "port": 0})", R"({"name": "x", "host": "a", "port": 70000})",
                            R"({"name": "a\u0007", "host": "a"})", R"({"name": "", "host": "a"})", R"([])"}) {
        error.clear();
        CHECK(add(s, "ssh", bad) == HostAdded::No && !error.empty());
    }
    CHECK(add(s, "cloud", R"({"name": "x", "host": "a"})") == HostAdded::No && add(s, "tftp", R"({"host": "a"})") == HostAdded::No);
    Json broken = json(R"({"hostLookup": {"nas": 1}})");  // not written over
    CHECK(add(broken, "ssh", R"({"host": "a"})") == HostAdded::No);

    // Edited in a plugin: what is the machine's changes for all, the rest for that plugin alone.
    s = json(R"({"rdpHosts": [{"name": "PC", "host": "pc"}], "hostLookup": [
        {"name": "nas", "host": "10.0.0.5", "note": "kept", "plugins": {"rdp": {}, "ssh": {"user": "me"},
         "webconsoles": {"url": "https://{host}:5001/x"}, "cloud": {"provider": "hyperv", "target": "nas"}}},
        {"name": "pi", "host": "10.0.0.6", "plugins": {"rdp": {"port": 3390}}}]})");
    std::vector<RdpHost> rdp = LoadRdpHosts(HostsFor(s, "rdp"), nullptr);
    CHECK(rdp.size() == 3 && rdp[0].name == "PC" && rdp[2].port == 3390);
    const auto rdpJson = [&] {
        Json list = Json::MakeArray();
        for (const RdpHost& h : rdp) list.push(RdpHostToJson(h));
        return list;
    };
    SettingsChanges none;
    CHECK(HostsSaved(s, "rdp", HostsFor(s, "rdp"), none) && none.empty());
    s = change(s, HostsInOnePlace(s));  // PC, nas, pi
    CHECK(s["hostLookup"].size() == 3 && s["rdpHosts"].size() == 0 && HostsInOnePlace(s).empty());
    CHECK(HostsSaved(s, "rdp", rdpJson(), none) && none.empty());
    rdp[1].host = "10.0.0.7";
    rdp[1].production = true;
    rdp[1].timezone = "Europe/London";
    rdp[1].user = "ops";
    rdp.push_back(rdp[0]);
    rdp.back().name = "New";
    Json t = save(s, "rdp", rdpJson());
    // The new one, at the address of PC, is another entry of it.
    CHECK(t["hostLookup"].size() == 3 && t["hostLookup"].at(0)["plugins"]["rdp"].at(1)["name"].asString() == "New");
    CHECK(t["hostLookup"].at(1)["note"].asString() == "kept" && LoadRdpHosts(HostsFor(t, "rdp"), nullptr).size() == 4);
    const Host nas = LoadSshSettings(HostsFor(t, "ssh"), Json(), nullptr).hosts.at(0);
    CHECK(nas.host == "10.0.0.7" && nas.production && nas.timezone == "Europe/London" && nas.user == "me");
    const wc::WebConsole page = wc::LoadWebConsoles(HostsFor(t, "webconsoles")).at(0);
    CHECK(page.url == "https://10.0.0.7:5001/x" && page.production && page.name == "nas");
    Json cloudSettings = Json::MakeObject();
    cloudSettings.set("hosts", HostsFor(t, "cloud"));
    CHECK(cloud::ParseCloudSettings(cloudSettings).hosts.at(0).production);
    t = save(t, "cloud", HostsFor(t, "cloud"));
    CHECK(!t.has("cloud"));

    // Renamed: for one plugin of several that alone, so that SSH's tunnels still find it; for the only one, the machine.
    rdp = LoadRdpHosts(HostsFor(s, "rdp"), nullptr);
    rdp[1].name = "desk";
    rdp[2].name = "raspberry";
    t = save(s, "rdp", rdpJson());
    CHECK(LoadSshSettings(HostsFor(t, "ssh"), Json(), nullptr).hosts.at(0).name == "nas");
    CHECK(LoadRdpHosts(HostsFor(t, "rdp"), nullptr).at(1).name == "desk" && t["hostLookup"].at(2)["name"].asString() == "raspberry");

    // Removed: only from that plugin, and from the lookup list with its last.
    rdp.resize(1);
    t = save(s, "rdp", rdpJson());
    CHECK(t["hostLookup"].size() == 2 && HostsFor(t, "rdp").size() == 1 && HostsFor(t, "ssh").size() == 1);

    // One that a plugin doesn't show, as its own list has the name, isn't taken for removed.
    s = json(R"({"rdpHosts": [{"name": "nas", "host": "a"}], "hostLookup": [{"name": "nas", "host": "b", "plugins": {"rdp": {}}}, 5]})");
    std::vector<std::string> warnings;
    rdp = LoadRdpHosts(HostsFor(s, "rdp"), &warnings);
    CHECK(rdp.size() == 1 && rdp[0].host == "a" && warnings.size() == 1);
    t = save(s, "rdp", rdpJson());
    CHECK(HostsFor(t, "rdp").size() == 2 && HostsFor(t, "rdp").at(1)["name"].asString() == "nas (b:3389)" && t["hostLookup"].at(2).asInt() == 5);

    // An IPv6 address, written as each plugin writes it.
    s = json(R"({"hostLookup": [{"name": "six", "host": "fd00::5", "plugins": {"ssh": {}, "vnc": {}, "webconsoles": {"url": "http://{host}/"}}}]})");
    CHECK(LoadSshSettings(HostsFor(s, "ssh"), Json(), nullptr).hosts.at(0).host == "fd00::5");
    CHECK(LoadVncHosts(HostsFor(s, "vnc"), nullptr).at(0).host == "[fd00::5]");
    CHECK(HostsFor(s, "webconsoles").at(0)["url"].asString() == "http://[fd00::5]/");
    CHECK(same(save(s, "vnc", HostsFor(s, "vnc")), s) && same(save(s, "webconsoles", HostsFor(s, "webconsoles")), s));
    CHECK(add(s, "vnc", R"({"name": "x", "host": "[fd00::5]"})") == HostAdded::Already);

    // In connection books, without secrets.
    s = json(R"({"hostLookup": [{"name": "a", "host": "b", "plugins": {"ssh": {"password": "leak", "user": "u"}}}]})");
    const Json book = BuildConnectionBook(s);
    CHECK(book["hostLookup"].at(0)["plugins"]["ssh"]["user"].asString() == "u" && book.Dump().find("leak") == std::string::npos);
}

// Every host in one record: moved there from the plugins' own lists without losing any, and changed as a whole.
static void TestHostRecords() {
    const auto json = [](const char* text) {
        Json j;
        CHECK(Json::Parse(text, j));
        return j;
    };
    const auto names = [](const Json& hosts) {
        std::string out;
        for (size_t i = 0; i < hosts.size(); ++i) out += (i ? "|" : "") + hosts.at(i)["name"].asString();
        return out;
    };
    Json s = json(R"j({"theme": "dark",
        "hosts": [{"name": "Web", "host": "10.0.0.1", "user": "me", "timezone": "UTC", "mine": 1}, {"name": "Sw", "protocol": "telnet", "host": "sw"}, 7,
                  {"name": "Web 2", "host": "10.0.0.1", "port": 2222}],
        "telnetHosts": [{"host": "sw", "name": "Switch"}, {"name": "no address"}],
        "rdpHosts": [{"name": "PC", "host": "[fd00::1]", "production": true}, {"name": "PC", "host": "pc2", "port": 70000}],
        "vncHosts": "odd",
        "webConsoles": [{"name": "Web", "url": "https://10.0.0.1:5001/x"}, {"name": "Prod page", "url": "http://10.0.0.1/", "production": true}, {"name": "bad", "url": "nothing"}],
        "cloud": {"hyperv": false, "hosts": [{"name": "vm", "provider": "hyperv", "target": "vm"}]},
        "tunnels": [{"name": "t", "host": "Web", "type": "dynamic"}],
        "hostLookup": [{"name": "Box (10.0.0.1:80)", "host": "10.0.0.1", "plugins": {"webconsoles": {"url": "http://{host}:81/"}}},
                       {"name": "six", "host": "fd00::1", "note": "kept", "plugins": {"ssh": {}, "later": {"a": 1}}}]})j");
    const Json before = s;
    s = WithChanges(s, HostsInOnePlace(s));
    CHECK(HostsInOnePlace(s).empty() && s["theme"].asString() == "dark");
    CHECK(s["hosts"].Dump(0) == "[7]" && s["telnetHosts"].size() == 1 && s["rdpHosts"].size() == 0 && s["vncHosts"].asString() == "odd" && s["webConsoles"].size() == 1);
    CHECK(!s["cloud"].has("hosts") && s["cloud"].has("hyperv"));
    // Every plugin has what it had, one more where two had the same name.
    CHECK(names(HostsFor(s, "ssh")) == "|Web|Web 2|six" && names(HostsFor(s, "telnet")) == "no address|Switch|Sw");
    CHECK(names(HostsFor(s, "rdp")) == "PC|PC (pc2:70000)" && HostsFor(s, "rdp").at(0)["host"].asString() == "[fd00::1]");
    CHECK(names(HostsFor(s, "webconsoles")) == "bad|Web|Prod page|Box (10.0.0.1:80)" && names(HostsFor(s, "cloud")) == "vm");
    CHECK(HostsFor(s, "ssh").at(1)["user"].asString() == "me" && HostsFor(s, "ssh").at(1)["mine"].asInt() == 1);
    CHECK(HostsFor(s, "webconsoles").at(1)["url"].asString() == "https://10.0.0.1:5001/x");
    // The page was the only one marked: the computer is now, and the others say they aren't.
    CHECK(HostsFor(s, "webconsoles").at(2)["production"].asBool() && !HostsFor(s, "webconsoles").at(1)["production"].asBool() && !HostsFor(s, "ssh").at(1)["production"].asBool());
    CHECK(HostsFor(s, "ssh").at(1)["timezone"].asString() == "UTC" && HostsFor(s, "ssh").at(2)["timezone"].asString().empty());

    const auto find = [&](const Json& settings, const char* host) {
        for (const HostRecord& h : AllHosts(settings))
            if (h.host == host) return h;
        return HostRecord{};
    };
    CHECK(AllHosts(before) == AllHosts(s) && AllHosts(s).size() == 5);
    const HostRecord web = find(s, "10.0.0.1");
    CHECK(web.name == "Web" && web.uses.size() == 5 && web.production && web.productionDiffers && web.seenBy == (std::set<std::string>{"netmap", "ssh", "webconsoles"}));
    CHECK(find(s, "fd00::1").uses.size() == 2);

    // Changed as a whole. The tunnel still finds its host.
    std::string error;
    const auto save = [&](const HostRecord* from, const HostRecord* to) {
        SettingsChanges changes;
        error.clear();
        const bool ok = SaveHost(s, from, to, changes, error);
        CHECK(ok == error.empty() && (ok || changes.empty()));
        s = WithChanges(s, changes);
        return ok;
    };
    HostRecord to = web;
    CHECK(save(&web, &to) && find(s, "10.0.0.1") == web);
    to.name = "Main";
    to.host = "10.0.0.9";
    to.productionDiffers = false;
    to.timezone = "Europe/London";
    to.type = "server";
    to.mac = "00:11:22:33:44:55";
    to.portNames = {{3000, "Grafana"}, {5001, "Pages"}};
    to.seenBy = {"ssh", "vnc"};
    CHECK(save(&web, &to));
    HostRecord now = find(s, "10.0.0.9");
    CHECK(now.name == "Main" && now.production && !now.productionDiffers && now.timezone == "Europe/London" && now.type == "server" && now.mac == to.mac && now.portNames == to.portNames);
    CHECK(now.seenBy == to.seenBy && now.uses.size() == 6);
    CHECK(names(HostsFor(s, "ssh")) == "|Main|Web 2|six" && s["tunnels"].at(0)["host"].asString() == "Main");
    CHECK(HostsFor(s, "ssh").at(1)["production"].asBool() && HostsFor(s, "ssh").at(2)["timezone"].asString() == "Europe/London");
    CHECK(HostsFor(s, "vnc").size() == 1 && HostsFor(s, "vnc").at(0)["host"].asString() == "10.0.0.9");

    // Hidden from Web Consoles: its entries are kept, also when that plugin saves the hosts it does see, or adds one.
    CHECK(names(HostsFor(s, "webconsoles")) == "bad" && HostsFor(s, "webconsoles", true).size() == 4 && s["hostLookup"].Dump().find("5001/x") != std::string::npos);
    SettingsChanges changes;
    CHECK(HostsSaved(s, "webconsoles", json(R"([{"name": "New", "url": "http://new/"}])"), changes));
    s = WithChanges(s, changes);
    CHECK(names(HostsFor(s, "webconsoles")) == "New" && HostsFor(s, "webconsoles", true).size() == 4);
    std::string name;
    changes.clear();
    CHECK(AddHost(s, "webconsoles", json(R"({"name": "x", "url": "https://10.0.0.9:5001/"})"), changes, name, error) == HostAdded::Yes && name == "Main");
    CHECK(HostsFor(WithChanges(s, changes), "webconsoles").size() == 4);  // there again, and not twice
    // A book that has it doesn't show it there either.
    ConnectionBookSummary sum;
    CHECK(MergeConnectionBook(s, json(R"({"webConsoles": [{"name": "prod page", "url": "http://10.0.0.9/"}]})"), true, sum).empty() && sum.skipped == 1);
    now = find(s, "10.0.0.9");
    to = now;
    to.seenBy.insert("webconsoles");
    CHECK(save(&now, &to) && HostsFor(s, "webconsoles").size() == 4);

    // What can't be.
    now = to = find(s, "10.0.0.9");
    CHECK(!save(&now, nullptr) && error.find("tunnel") != std::string::npos);
    to.seenBy.erase("ssh");
    CHECK(!save(&now, &to) && error.find("tunnel") != std::string::npos);
    for (const auto& [n, h] : std::vector<std::pair<const char*, const char*>>{{"", "a"}, {"a", ""}, {"a", "b c"}, {"a", "-b"}, {"Switch", "a"}, {"a", "FD00::1"}}) {
        to = now;
        to.name = n;
        to.host = h;
        CHECK(!save(&now, &to));
    }
    to = now;
    to.seenBy.insert("cloud");
    CHECK(!save(&now, &to));
    to = now;
    to.host = "gone";
    CHECK(!save(&to, &now));
    CHECK(find(s, "10.0.0.9") == now);

    // Added, with the usual port of each plugin; and removed.
    HostRecord added;
    added.name = "Web 2";  // SSH has one of that name
    added.host = "[fd00::2]";
    added.seenBy = {"ssh", "rdp", "webconsoles", "netmap"};
    CHECK(save(nullptr, &added) && HostsFor(s, "rdp").at(2)["host"].asString() == "[fd00::2]");
    CHECK(names(HostsFor(s, "ssh")).find("Web 2 (fd00::2:22)") != std::string::npos);
    now = find(s, "fd00::2");
    CHECK(now.uses.size() == 3 && now.uses[0].port == 22 && now.uses[2].port == 443 && save(&now, nullptr) && find(s, "fd00::2").name.empty());

    // A list of entries: one of them at another address leaves the others where they are.
    s = json(R"({"hostLookup": [{"name": "a", "host": "h", "plugins": {"ssh": [{}, {"name": "b", "port": 23}]}}]})");
    changes.clear();
    CHECK(HostsSaved(s, "ssh", json(R"([{"name": "a", "host": "h"}, {"name": "b", "host": "h2", "port": 23}])"), changes));
    s = WithChanges(s, changes);
    CHECK(s["hostLookup"].size() == 2 && s["hostLookup"].at(1)["host"].asString() == "h2" && HostsFor(s, "ssh").at(1)["port"].asInt() == 23);

    // What the map sets by hand.
    HostRecord known;
    known.name = "a";
    known.portNames = {{8080, "Pages"}};
    s = WithChanges(s, HostDetailsSaved(s, {"H", "h2"}, known));
    CHECK(find(s, "h").portNames == known.portNames && find(s, "h2").portNames.empty() && HostDetailsSaved(s, {"h"}, known).empty());
    s = WithChanges(s, HostDetailsSaved(s, {"10.9.9.9"}, known));
    CHECK(find(s, "10.9.9.9").name == "a (10.9.9.9)" && find(s, "10.9.9.9").uses.empty() && HostDetailsSaved(s, {"10.8.8.8"}, HostRecord{}).empty());
    // And a book brings them, without taking what is here.
    sum = {};
    Json other = json(R"({"hostLookup": [{"name": "z", "host": "10.9.9.9", "portNames": [{"port": 8080, "name": "Theirs"}, {"port": 1, "name": "One"}, {"port": 0, "name": "x"}]}]})");
    s = WithChanges(s, MergeConnectionBook(s, BuildConnectionBook(other), false, sum));
    CHECK((find(s, "10.9.9.9").portNames == std::map<int, std::string>{{1, "One"}, {8080, "Pages"}}) && sum.updated == 1);
    CHECK(MergeConnectionBook(s, BuildConnectionBook(other), false, sum).empty());

    // Passwords in a list of entries stay out of a book.
    s = json(R"({"hostLookup": [{"name": "a", "host": "h", "plugins": {"ssh": [{"password": "leak"}, {"name": "b", "port": 1, "password": "leak"}]}}]})");
    CHECK(BuildConnectionBook(s).Dump().find("leak") == std::string::npos);
    // Not a list: nothing is written over it.
    s = json(R"({"hostLookup": {"a": 1}, "rdpHosts": [{"name": "a", "host": "b"}]})");
    CHECK(HostsInOnePlace(s).empty() && !SaveHost(s, nullptr, &added, changes, error) && MergeHosts(s, before, true, *std::make_unique<HostsMerged>()).empty());
}

static void TestScannerInput() {
    using namespace scan;
    std::vector<Target> t;
    std::vector<int> p;
    std::string error;
    const auto count = [&](const std::string& text) {
        error.clear();
        const bool ok = ParseTargets(text, t, error);
        CHECK(ok == error.empty());
        return ok ? static_cast<int>(t.size()) : -1;
    };
    CHECK(count("192.168.1.0/24") == 254 && AddressText(t.front().address) == "192.168.1.1" && AddressText(t.back().address) == "192.168.1.254");
    CHECK(count("192.168.1.77/24") == 254 && count("10.0.0.0/20") == 4094 && count("10.0.0.4/31") == 2 && count("10.0.0.4/32") == 1);
    CHECK(count("192.168.1.1-50") == 50 && count("192.168.1.200-192.168.2.20") == 77 && count("10.0.0.1 - 3, 10.0.0.2 10.0.0.9") == 4);
    CHECK(count("nas, nas.lan  my-nas;192.168.1.5") == 4 && t[2].name == "my-nas" && t[2].address == 0);
    CHECK(count("127.0.0.1") == 1 && count("10.0.0.0-10.0.15.255") == 4096);
    for (const char* bad : {"", " , ", "192.168.1.*", "192.168.1.0/33", "192.168.1.0/", "192.168.1.50-1", "192.168.1.300", "192.168.1",
                            "http://nas.lan", "nas.lan:22", "10.0.0.0/8", "0.0.0.0/0", "fd00::12", "fe80::1", "224.0.0.1", "0.0.0.0",
                            "255.255.255.255", "-nas", "10.0.0.1-10.0.0.300", "10.0.0.0-10.0.16.0", "10.0.0.0/20, 10.1.0.0/20", "1.2.3.4.5"})
        CHECK(count(bad) == -1);
    const auto ports = [&](const char* text) {
        error.clear();
        const bool ok = ParsePorts(text, p, error);
        CHECK(ok == error.empty());
        return ok ? static_cast<int>(p.size()) : -1;
    };
    CHECK(ports("443, 22,80 22") == 3 && p == (std::vector<int>{22, 80, 443}));
    CHECK(ports("8000-8100") == 101 && ports("1-65535") == 65535 && ports("8000 - 8002") == 3 && ports("") == 0 && ports(UsualPorts(BuiltInServices()).c_str()) == 15);
    for (int port : p) CHECK(FindService(BuiltInServices(), port) && !FindService(BuiltInServices(), port)->plugin.empty());
    for (const char* bad : {"ssh", "0", "70000", "8100-8000", "22-", "-22", "22.5", "0-5", "1-2-3"}) CHECK(ports(bad) == -1);

    CHECK(LocalRange(0xC0A8014D, 24) == "192.168.1.0/24" && LocalRange(0x0A01024D, 8) == "10.1.2.0/24" && LocalRange(0x0A01024D, 28) == "10.1.2.64/28");
    CHECK(CleanName("nas.lan.") == "nas.lan" && CleanName("a b").empty() && CleanName("-x").empty() && CleanName("x\"y").empty());

    // The likeliest ways to add a host first, and what each plugin makes of its entry.
    const std::vector<Service>& usual = BuiltInServices();
    std::vector<Choice> choices = Choices({{22}, {443}, {9000}}, usual);
    CHECK(choices.size() == 2 + 7 + 7 && choices[0].label == "SSH, port 22" && choices[1].label == "Web Consoles, port 443" && choices[2].port == 9000);
    CHECK(choices[1].https && !choices[0].https);
    // A port that served a web page is for Web Consoles; one asked in vain, or listed for no plugin, may be anything.
    choices = Choices({{3306}, {9000, Web::Http}, {9443, Web::Https}, {9500, Web::No}}, usual);
    CHECK(choices.size() == 2 + 14 + 7 && choices[0].label == "Web Consoles, port 9000" && !choices[0].https && choices[1].https && choices[2].port == 3306);
    CHECK(Choices({}, usual).size() == 7);
    CHECK(PortText({22}, usual) == "22 SSH" && PortText({9000, Web::Http}, usual) == "9000 web page" && PortText({9000, Web::No}, usual) == "9000" &&
          PortText({9443, Web::Https}, usual) == "9443 web page (HTTPS)");
    // The user's own list comes before what a port answered.
    std::vector<Service> mine = usual;
    mine.push_back({9000, "SSH", "ssh"});
    CHECK(Choices({{9000, Web::Http}}, mine)[0].plugin == "ssh" && PortText({9000, Web::Http}, mine) == "9000 SSH");
    const auto entry = [&](const char* plugin, int port) {
        const Service* s = FindService(usual, port);
        Json list = Json::MakeArray();
        list.push(HostEntry({plugin, port, "", port == 0 || (s && s->https)}, "10.0.0.5", "nas"));
        return list;
    };
    CHECK(LoadSshSettings(entry("ssh", 2222), Json(), nullptr).hosts.at(0).port == 2222 && LoadRdpHosts(entry("rdp", 0), nullptr).at(0).port == 3389);
    CHECK(LoadTelnetHosts(entry("telnet", 23), Json(), nullptr, nullptr).size() == 1 && LoadVncHosts(entry("vnc", 5901), nullptr).at(0).port == 5901);
    CHECK(ftp::SitesFromJson(entry("ftp", 21)).at(0).security == ftp::Security::kExplicitTls);
    CHECK(ftp::SitesFromJson(entry("ftp", 990)).at(0).security == ftp::Security::kImplicitTls);
    CHECK(rcon::LoadRconServers(entry("rcon", 27015)).at(0).game == "source" && rcon::LoadRconServers(entry("rcon", 0)).at(0).port == 25575);
    const auto url = [&](int port) { return wc::LoadWebConsoles(entry("webconsoles", port)).at(0).url; };
    CHECK(url(80) == "http://10.0.0.5/" && url(443) == "https://10.0.0.5/" && url(0) == "https://10.0.0.5/" && url(8006) == "https://10.0.0.5:8006/" &&
          url(9000) == "http://10.0.0.5:9000/");
    CHECK(HostEntry({"webconsoles", 9443, "", true}, "10.0.0.5", "")["url"].asString() == "https://10.0.0.5:9443/");
    CHECK(HostEntry({"ssh", 22, ""}, "10.0.0.5", "")["name"].asString() == "10.0.0.5");

    // New ports: not those saved for a plugin, by address or name, nor those asked about before.
    Json rdp, web;
    CHECK(Json::Parse(R"([{"name": "pc", "host": "10.0.0.5"}, {"host": ""}])", rdp) && Json::Parse(R"([{"url": "https://NAS.lan:9443/"}])", web));
    std::set<std::pair<std::string, int>> saved = HostPlaces("rdp", rdp);
    CHECK(saved.size() == 1 && saved.count({"10.0.0.5", 3389}) && HostPlaces("cloud", rdp).empty() && HostPlaces("x", rdp).empty());
    saved.merge(HostPlaces("webconsoles", web));
    const std::vector<Found> found = {{0x0A000005, "", "", {{22}, {3389}, {3306}, {9000, Web::Https}}},
                                      {0x0A000006, "", "nas.lan", {{443}, {9443, Web::Https}}},
                                      {0x0A000007, "Box", "Box", {{7000, Web::No}}}};
    const std::vector<NewPort> fresh = NewPorts(found, usual, saved, Json());
    CHECK(fresh.size() == 5 && fresh[0].host == "10.0.0.5" && fresh[0].plugin == "ssh" && fresh[1].port.port == 3306 && fresh[1].plugin.empty());
    CHECK(fresh[2].plugin == "webconsoles" && fresh[2].https && fresh[3].name == "nas.lan" && fresh[3].https && fresh[4].host == "Box" && fresh[4].plugin.empty());
    Json asked = WithAsked(Json(), {fresh[0], fresh[4]});
    CHECK(asked.Dump(0) == WithAsked(asked, {fresh[4]}).Dump(0) && NewPorts(found, usual, saved, asked).size() == 3);
    asked = WithAsked(asked, fresh);
    CHECK(NewPorts(found, usual, saved, asked).empty() && asked["10.0.0.5"].size() == 3 && asked["box"].size() == 1);
    for (const char* bad : {"[]", "7", R"({"10.0.0.5": 22, "box": ["7000", null, {}]})"}) {
        Json odd;
        CHECK(Json::Parse(bad, odd) && NewPorts(found, usual, saved, odd).size() == 5 && NewPorts(found, usual, saved, WithAsked(odd, fresh)).empty());
    }

    // One computer, typed to be added by hand.
    Target one;
    CHECK(ParseHost(" nas.lan ", one, error) && one.name == "nas.lan" && ParseHost("10.0.0.5", one, error) && one.address == 0x0A000005 && one.name.empty());
    for (const char* bad : {"", "  ", "a b", "10.0.0.1-5", "10.0.0.0/24", "http://nas", "nas:22", "10.0.0.300", "fd00::1", "-x"}) {
        error.clear();
        CHECK(!ParseHost(bad, one, error) && !error.empty());
    }
}

// The list of what is on each port: checked, saved, and read again.
static void TestNetmapMap() {
    using namespace netmap;
    CHECK(CleanMac("AA-BB-CC-00-11-22") == "aa:bb:cc:00:11:22" && CleanMac("aabb.cc00.1122") == "aa:bb:cc:00:11:22" && CleanMac("aabbcc001122") == "aa:bb:cc:00:11:22");
    for (const char* bad : {"", "aa:bb", "00:00:00:00:00:00", "ff:ff:ff:ff:ff:ff", "01:00:5e:00:00:01", "aa:bb:cc:00:11:2g", "aa:bb:cc:00:11:22:33"})
        CHECK(CleanMac(bad).empty());
    CHECK(CleanText("  a\r\n\x1b[31mb\t c ") == "a [31mb c" && CleanText("x\xE2\x80\xAEy") == "x y" && CleanText("\xED\xA0\x80z") == "z");
    CHECK(CleanText(std::string(300, 'a')).size() == 103 && CleanText("caf\xC3\xA9") == "caf\xC3\xA9");
    CHECK(KindFromText("HP LaserJet 400, Linux 4.1") == Kind::Printer && KindFromText("EAP650") == Kind::AccessPoint && KindFromText("Linux nas 5.10") == Kind::Storage);
    CHECK(KindFromText("UDM Pro") == Kind::Router && KindFromText("8-port Gigabit Switch") == Kind::Switch && KindFromText("Bananas") == Kind::Unknown);
    for (const KindName& k : Kinds()) CHECK(KindFromId(k.id) == k.kind && !std::string(KindLabel(k.kind)).empty());

    // The lookup list's hosts come and go; what was set for one stays through a rename and a change of address.
    Map map;
    CHECK(SyncLookup(map, {{"nas", "192.0.2.10"}, {"sw", "192.0.2.2"}, {"pc", "192.0.2.30"}}) && map.devices.size() == 3);
    CHECK(!SyncLookup(map, {{"nas", "192.0.2.10"}, {"sw", "192.0.2.2"}, {"pc", "192.0.2.30"}}));
    const auto named = [&](const std::string& name) -> Device* {
        for (Device& d : map.devices)
            if (d.Name() == name) return &d;
        return nullptr;
    };
    const auto linked = [&](const std::string& a, const std::string& b) {
        const std::vector<Link> shown = map.Shown();
        return named(a) && named(b) && std::any_of(shown.begin(), shown.end(), [&](const Link& l) { return l.Joins(named(a)->id, named(b)->id); });
    };
    const int nas = named("nas")->id, sw = named("sw")->id, pc = named("pc")->id;
    *named("nas") = [&] { Device d = *named("nas"); d.kind = Kind::Storage; d.kindByHand = d.positioned = d.placed = true; d.x = 700; d.y = -40; return d; }();
    Connect(map, nas, sw);
    Connect(map, sw, nas);
    Connect(map, nas, nas);
    CHECK(map.links.size() == 1);
    SyncLookup(map, {{"storage", "192.0.2.10"}, {"sw", "192.0.2.3"}, {"pc", "192.0.2.30"}});
    CHECK(named("storage") && named("storage")->id == nas && named("sw")->host == "192.0.2.3" && linked("storage", "sw"));

    // A controller's report: found by address and MAC address, without touching what was set by hand.
    Report home;
    home.source = "controller:Home";
    home.devices = {{"Gateway", "192.0.2.1", "02:00:00:00:00:01", "UDM", Kind::Router, false},
                    {"Core switch", "192.0.2.3", "02:00:00:00:00:02", "USW", Kind::Switch, false},
                    {"NAS-1", "192.0.2.10", "02:00:00:00:00:10", "", Kind::Computer, true},
                    {"Guest phone", "192.0.2.99", "02:00:00:00:00:99", "", Kind::Phone, true}};
    home.links = {{0, 1}, {1, 2, "port 4"}, {1, 3, "", "", Medium::Wireless}, {9, 1}, {1, 1}};
    Apply(map, home, {}, false);
    CHECK(map.devices.size() == 4 && !named("Guest phone") && named("Gateway")->kind == Kind::Router);
    CHECK(named("storage")->kind == Kind::Storage && named("storage")->x == 700 && named("storage")->mac == "02:00:00:00:00:10" && named("sw")->kind == Kind::Switch);
    CHECK(linked("Gateway", "sw") && linked("storage", "sw") && map.Shown().size() == 2);
    for (const Link& l : map.Shown()) CHECK(!l.Joins(nas, sw) || (l.by.empty() && l.PortOf(sw) == "port 4" && l.PortOf(nas).empty()));
    Apply(map, home, {}, true);
    CHECK(map.devices.size() == 5 && linked("sw", "Guest phone"));
    const Map settled = map;
    Apply(map, home, {}, true);
    CHECK(map == settled);  // the same again changes nothing

    // One taken away by hand stays away, until it is made by hand again.
    Disconnect(map, named("Gateway")->id, sw);
    CHECK(!linked("Gateway", "sw"));
    Apply(map, home, {}, true);
    CHECK(!linked("Gateway", "sw") && map.cut.size() == 1);
    Connect(map, sw, named("Gateway")->id);
    CHECK(linked("Gateway", "sw") && map.cut.empty());
    Disconnect(map, named("Gateway")->id, sw);

    // What two switches say of the cable between them, seen from either end, and what is set by hand before it.
    {
        Map two;
        for (int i = 1; i <= 3; ++i) {
            Device d;
            d.id = i;
            d.byHand = true;
            two.devices.push_back(d);
        }
        two.links = {{1, 2, "gi1", "", Medium::Unknown, 1000, "snmp:1"}, {2, 1, "gi24", "gi9", Medium::Fibre, 0, "snmp:2"}};
        CHECK((two.Shown() == std::vector<Link>{{1, 2, "gi1", "gi24", Medium::Fibre, 1000, "snmp:1"}}));
        SetConnection(two, {2, 1});  // nothing to set
        CHECK(two.links.size() == 2);
        SetConnection(two, {2, 1, "port 7", "", Medium::Copper, 0, "x"});
        CHECK((two.Shown() == std::vector<Link>{{2, 1, "port 7", "gi1", Medium::Copper, 1000, ""}}));
        CHECK((two.Between(1, 2, true) == Link{1, 2, "", "port 7", Medium::Copper, 0, ""} && two.Between(1, 2, false) == Link{1, 2, "gi1", "gi24", Medium::Fibre, 1000, ""}));
        Report again;
        again.source = "snmp:1";
        again.self = 1;
        again.devices = {{}};
        Apply(two, again, {}, true);  // what it says no longer goes; what was set by hand stays
        CHECK(two.Between(1, 2, true).farPort == "port 7" && two.Between(1, 2, false).port == "gi9");
        SetConnection(two, {1, 2, "", "", Medium::Unknown, 2500, ""});
        SetConnection(two, {1, 9, "p", "", Medium::Unknown, 1, ""});
        SetConnection(two, {1, 1, "p", "", Medium::Unknown, 1, ""});
        CHECK(two.links.size() == 2 && two.Shown().size() == 1 && two.Shown()[0].speed == 2500 && two.Shown()[0].medium == Medium::Fibre);
        SetConnection(two, {1, 3, "", "", Medium::Wireless, 0, ""});
        CHECK(two.Shown().size() == 2);
        Json out = Json::MakeObject();
        MapToJson(two, out);
        CHECK(MapFromJson(out) == two);
    }
    CHECK(SpeedClass(0) == 0 && SpeedClass(-5) == 0 && SpeedClass(100) == 1 && SpeedClass(1000) == 2 && SpeedClass(5000) == 3 && SpeedClass(10000) == 4 && SpeedClass(400000) == 5);
    CHECK(SpeedText(0).empty() && SpeedText(866) == "866 Mbps" && SpeedText(2500) == "2.5 Gbps" && SpeedText(10000) == "10 Gbps" && std::string(SpeedClassLabel(99)) == "Not known");
    CHECK(CleanPort(" 12 ") == "port 12" && CleanPort("gi1") == "gi1" && CleanPort("").empty());
    CHECK(ShortPort("port 4") == "4" && ShortPort("Port12") == "12" && ShortPort("GigabitEthernet1/0/4") == "Gi1/0/4" && ShortPort("TenGigabitEthernet1/1") == "Te1/1");
    CHECK(ShortPort("Portal") == "Portal" && ShortPort("port") == "port" && ShortPort("sfp-sfpplus1") == "sfp-sfpplus1" && ShortPort("").empty());

    // Hidden rather than taken off, as it would come back.
    Remove(map, named("Guest phone")->id);
    CHECK(named("Guest phone")->hidden && !linked("sw", "Guest phone"));
    Apply(map, home, {}, true);
    CHECK(named("Guest phone")->hidden);
    Device own;
    own.id = map.NewId();
    own.byHand = true;
    own.name = "Dumb switch";
    map.devices.push_back(own);
    Connect(map, own.id, pc);
    Remove(map, own.id);
    CHECK(!map.Find(own.id) && !linked("pc", "Dumb switch"));

    // What is saved comes back the same, the ports found too.
    Place(map, Arrange::Missing);
    Device& looked = *map.Find(pc);
    looked.ports = {{22}, {443, scan::Web::Https}, {8080, scan::Web::Http}, {9100, scan::Web::No}};
    looked.portsAt = 1798000000;
    looked.portsOf = looked.host;
    Json saved = Json::MakeObject(), read;
    MapToJson(map, saved);
    std::vector<std::string> warnings;
    Map without = map;  // what was set by hand for a host is in its record
    for (Device& d : without.devices)
        if (!d.lookup.empty()) d.kindByHand = d.macByHand = false;
    CHECK(Json::Parse(saved.Dump(), read) && MapFromJson(read, &warnings) == without && warnings.empty());

    CHECK(MapFromJson(read).Find(pc)->ports.size() == 4 && MapFromJson(read).Find(pc)->portsAt == 1798000000);
    {
        Map moved = map;  // at another address since: they aren't its ports
        moved.Find(pc)->host = "192.0.2.99";
        Json other = Json::MakeObject();
        MapToJson(moved, other);
        CHECK(MapFromJson(other).Find(pc)->portsAt == 0 && MapFromJson(other).Find(pc)->ports.empty());
        Json odd;
        Json::Parse(R"({"devices": [{"id": 1, "host": "a", "portsAt": 5, "ports": [0, 70000, "x", {"port": 80, "web": "?"}, null, 22.0]}, {"id": 2, "portsAt": "x", "ports": [22]}]})", odd);
        const Map some = MapFromJson(odd);
        CHECK(some.Find(1)->ports == (std::vector<scan::OpenPort>{{80}, {22}}) && some.Find(2)->ports.empty());
    }

    // What a source no longer reports goes, unless the user made it theirs.
    named("Gateway")->hidden = false;
    Report less = home;
    less.devices.resize(2);
    less.devices.erase(less.devices.begin());
    less.links.clear();
    Apply(map, less, {}, true);
    CHECK(!named("Gateway") && named("Guest phone") && linked("storage", "sw"));
    ForgetSourcesBut(map, {});
    CHECK(named("storage") && named("sw") && std::all_of(map.links.begin(), map.links.end(), [](const Link& l) { return l.by.empty(); }));
    SyncLookup(map, {{"sw", "192.0.2.3"}});
    CHECK(!named("storage") && !named("pc") && map.links.empty());

    // A device known by its MAC address alone turns out to be a host of the list; and an address that passes on.
    map = {};
    SyncLookup(map, {{"cam", "cam.example"}});
    Report first;
    first.source = "controller:A";
    first.devices = {{"", "", "02:00:00:00:00:05", "", Kind::Unknown, false}, {"x", "192.0.2.50", "02:00:00:00:00:06", "", Kind::Unknown, false}};
    first.links = {{0, 1, "p1"}};
    Apply(map, first, {}, true);
    CHECK(map.devices.size() == 3);
    first.devices[0].address = "192.0.2.5";
    Apply(map, first, {{"cam.example", "192.0.2.5"}}, true);
    CHECK(map.devices.size() == 2 && named("cam")->mac == "02:00:00:00:00:05" && named("cam")->host == "cam.example" && linked("cam", "x"));
    first.devices[1] = {"y", "192.0.2.50", "02:00:00:00:00:07", "", Kind::Unknown, false};
    Apply(map, first, {}, true);
    CHECK(map.devices.size() == 2 && !named("x") && named("y") && named("y")->mac == "02:00:00:00:00:07");

    // Of nonsense, what can be used.
    warnings.clear();
    CHECK(Json::Parse(R"({"devices": [{"id": 1, "name": "a", "x": 1e300, "y": 0, "kind": "toaster"}, {"id": 1}, {"id": -4}, {"id": 2.5}, {}, 7,
        {"id": 3, "x": 5, "y": 6, "placed": true, "seen": ["s", "s", "", 4]}], "links": [{"from": 1, "to": 3, "type": "string", "speed": 1e99, "port": 4}, {"from": 1, "to": 1}, {"from": 1, "to": 9}, 4],
        "cut": [{"from": 3, "to": 1}, {"from": 1e99, "to": 3}]})", read));
    map = MapFromJson(read, &warnings);
    CHECK(map.devices.size() == 2 && !map.devices[0].positioned && map.devices[1].placed && map.devices[1].seen.size() == 1);
    CHECK(map.links.size() == 1 && map.cut.size() == 1 && map.Shown().empty() && warnings.size() == 8 && map.links[0].speed == 0 && map.links[0].medium == Medium::Unknown);
    CHECK(MapFromJson(Json("x")).devices.empty() && MapFromJson(Json()).devices.empty());
}

// How many times the map's lines cross, run along each other, go through a device or its name, or are slanted.
static int NetmapTangles(const netmap::Map& map) {
    using namespace netmap;
    const auto routes = Routes(map);
    const auto boxes = Boxes(map, map.Shown());
    struct Piece {
        double x1, y1, x2, y2;
        size_t route;
    };
    std::vector<Piece> across, down;
    int tangles = 0;
    for (size_t i = 0; i < routes.size(); ++i)
        for (size_t j = 1; j < routes[i].points.size(); ++j) {
            const Spot &a = routes[i].points[j - 1], &b = routes[i].points[j];
            const Piece p{std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x), std::max(a.y, b.y), i};
            if (p.x2 - p.x1 > 0.01 && p.y2 - p.y1 > 0.01) ++tangles;
            (p.x2 - p.x1 > p.y2 - p.y1 ? across : down).push_back(p);
            for (const auto& [id, box] : boxes) {
                if (id == routes[i].link.from || id == routes[i].link.to) continue;
                const double wide = box.ports ? box.halfWidth : 70;
                if (p.x2 > box.x - wide && p.x1 < box.x + wide && p.y2 > box.y - box.up && p.y1 < box.y + box.under) ++tangles;
            }
        }
    for (const Piece& h : across)
        for (const Piece& v : down)
            if (h.route != v.route && v.x1 > h.x1 + 0.5 && v.x1 < h.x2 - 0.5 && h.y1 > v.y1 + 0.5 && h.y1 < v.y2 - 0.5) ++tangles;
    // Those of one kind from the same device are one line that branches. A line is up to 16 wide: there is a gap between two.
    const auto apart = [&](const Piece& a, const Piece& b) { return a.route < b.route && !(routes[a.route].shared && routes[b.route].shared); };
    for (const Piece& a : across)
        for (const Piece& b : across)
            if (apart(a, b) && std::abs(a.y1 - b.y1) < 17 && a.x1 < b.x2 && b.x1 < a.x2) ++tangles;
    for (const Piece& a : down)
        for (const Piece& b : down)
            if (apart(a, b) && std::abs(a.x1 - b.x1) < 17 && a.y1 < b.y2 && b.y1 < a.y2) ++tangles;
    return tangles;
}

// One IP address is one device, however many times it is in the lookup list, found or added.
static void TestNetmapSameAddress() {
    using namespace netmap;
    const auto device = [](int id, const char* lookup, const char* name, const char* host, const char* mac = "") {
        Device d;
        d.id = id;
        d.lookup = lookup;
        d.name = name;
        d.host = host;
        d.mac = mac;
        return d;
    };
    // As the lookup list has a machine with several ports of one plugin.
    std::vector<LookupHost> list = {{"box (192.0.2.7:8080)", "192.0.2.7"}, {"box", "192.0.2.7"}, {"box (192.0.2.7:9000)", "192.0.2.7"}, {"other", "192.0.2.8"}, {"none", ""}, {"none too", ""}};
    Map map;
    CHECK(SyncLookup(map, list) && map.devices.size() == 4 && map.devices[0].Name() == "box" && map.devices[0].aliases.empty());
    CHECK(!SyncLookup(map, list));

    // A map saved with a device for each: what was set for any of them stays, and what they are connected to.
    map = {};
    for (int i = 1; i <= 3; ++i) map.devices.push_back(device(i, list[static_cast<size_t>(i) - 1].name.c_str(), "", "192.0.2.7"));
    map.devices.push_back(device(4, "other", "", "192.0.2.8"));
    map.devices.push_back(device(5, "", "seen", "192.0.2.7", "02:00:00:00:00:07"));
    map.devices[1].kind = Kind::Server;
    map.devices[1].kindByHand = true;
    map.devices[2].x = 300;
    map.devices[2].positioned = map.devices[2].placed = map.devices[2].snmp = true;
    map.devices[0].hidden = true;
    map.devices[4].seen = {"controller:Home", SnmpSource(3)};
    map.devices[4].ports = {{22}, {80}};
    map.devices[4].portsAt = 5;
    map.devices[4].portsOf = "192.0.2.7";
    map.devices[2].portNames = {{80, "Pages"}};
    map.devices[4].portNames = {{80, "Other"}, {3000, "Grafana"}};
    map.links = {{1, 4, "", "", Medium::Copper}, {4, 2, "port 3", "", Medium::Fibre, 1000}, {5, 4, "", "port 4", Medium::Unknown, 0, SnmpSource(3)}, {1, 2}};
    map.cut = {{3, 4}, {1, 5}};
    CHECK(SyncLookup(map, list) && map.devices.size() == 4);
    const Device* box = map.Find(3);
    CHECK(box && box->Name() == "box" && box->kind == Kind::Server && box->kindByHand && box->x == 300 && box->placed && !box->hidden && box->snmp);
    CHECK(box->mac == "02:00:00:00:00:07" && box->seen == (std::vector<std::string>{"controller:Home", SnmpSource(3)}) && box->ports.size() == 2 && box->portsAt == 5);
    CHECK((map.links == std::vector<Link>{{3, 4, "", "port 3", Medium::Copper, 1000}, {3, 4, "", "port 4", Medium::Unknown, 0, SnmpSource(3)}}) && map.cut.empty());
    CHECK(!SyncLookup(map, list));
    // The names of its ports are those of both, and are saved in its record, not with the map.
    CHECK((box->portNames == std::map<int, std::string>{{80, "Pages"}, {3000, "Grafana"}}));
    Json names = Json::MakeObject();
    MapToJson(map, names);
    CHECK(MapFromJson(names).Find(3)->portNames.empty() && !MapFromJson(names).Find(3)->kindByHand);
    Json records;
    CHECK(Json::Parse(R"([{"name": "box", "host": "192.0.2.7", "type": "storage", "mac": "00-11-22-33-44-55", "portNames": [{"port": 9000, "name": "Files"}], "plugins": {}},
                          {"name": "box", "host": "192.0.2.8"}, {"name": "secret", "host": "192.0.2.9", "hiddenFrom": ["netmap"]}])", records));
    std::vector<LookupHost> known = LookupHosts(records);
    CHECK(known.size() == 2 && known[1].name == "box (192.0.2.8)");
    Map detailed = map;
    CHECK(UseDetails(detailed, known) && !UseDetails(detailed, known));
    CHECK(detailed.Find(3)->kind == Kind::Storage && detailed.Find(3)->mac == "00:11:22:33:44:55" && detailed.Find(3)->portNames.at(9000) == "Files" && detailed.Find(3)->portNames.size() == 1);
    known[0] = {"box", "192.0.2.7"};  // no longer set
    CHECK(UseDetails(detailed, known) && detailed.Find(3)->kind == Kind::Unknown && !detailed.Find(3)->macByHand && detailed.Find(3)->portNames.empty());
    for (const HostType& t : HostTypes()) CHECK(KindLabel(KindFromId(t.id)) == std::string(t.label));
    Json::Parse(R"({"devices": [{"id": 1, "portNames": [{"port": 0, "name": "a"}, {"port": 65536, "name": "b"}, {"port": 7, "name": " "}, {"port": 8}, 9, {"port": 10, "name": "c\n"}]},
                                {"id": 2, "portNames": {"port": 1, "name": "a"}}]})", names);
    CHECK((MapFromJson(names).Find(1)->portNames == std::map<int, std::string>{{10, "c"}}) && MapFromJson(names).Find(2)->portNames.empty());

    // Gone from the list one at a time: it stays until none is left; and it moves to another address with its name.
    list.erase(list.begin() + 1);
    SyncLookup(map, list);
    CHECK(map.Find(3) && map.Find(3)->Name() == "box (192.0.2.7:8080)");
    for (LookupHost& h : list)
        if (h.host == "192.0.2.7") h.host = "192.0.2.70";
    SyncLookup(map, list);
    CHECK(map.devices.size() == 4 && map.Find(3)->host == "192.0.2.70" && map.Find(3)->x == 300);

    // By its name in one entry and by its address in another: one device once a refresh has looked the name up.
    list = {{"nas", "NAS.example"}, {"nas web", "192.0.2.9"}, {"six", "192.0.2.6"}};
    map = {};
    SyncLookup(map, list);
    CHECK(map.devices.size() == 3);
    const std::map<std::string, std::string> found = {{"NAS.example", "192.0.2.9"}};
    Unite(map, found);
    CHECK(map.devices.size() == 2 && map.devices[0].host == "NAS.example" && map.devices[0].aliases == std::vector<std::string>{"192.0.2.9"});
    CHECK(!SyncLookup(map, list));
    Json saved = Json::MakeObject();
    MapToJson(map, saved);
    CHECK(MapFromJson(saved) == map);
    Report home;
    home.source = "controller:Home";
    home.devices = {{"a", "192.0.2.9", "02:00:00:00:00:09"}, {"b", "192.0.2.9", "02:00:00:00:00:19"}, {"c", "192.0.2.60", "02:00:00:00:00:60"}};
    home.links = {{0, 1}, {1, 2}};
    for (int again = 0; again < 2; ++again) CHECK((Apply(map, home, found, true) == std::vector<int>{1, 1, 4}) && map.devices.size() == 3 && map.Shown().size() == 1);
    // The name is at another address now: two devices again.
    Unite(map, {{"NAS.example", "192.0.2.90"}});
    CHECK(map.devices[0].aliases.empty() && SyncLookup(map, list) && map.devices.size() == 4);

    // Two that a controller has swap addresses: each is still itself. One that takes the address of one that is gone is it.
    map = {};
    home.links.clear();
    home.devices = {{"a", "192.0.2.1", "02:00:00:00:00:01"}, {"b", "192.0.2.2", "02:00:00:00:00:02"}};
    Apply(map, home, {}, true);
    Connect(map, 1, 2);
    std::swap(home.devices[0].address, home.devices[1].address);
    Apply(map, home, {}, true);
    CHECK(map.devices.size() == 2 && map.Find(1)->name == "a" && map.Find(1)->host == "192.0.2.2" && map.Find(2)->host == "192.0.2.1");
    home.devices = {{"a", "192.0.2.1", "02:00:00:00:00:01"}};
    CHECK(Apply(map, home, {}, true) == std::vector<int>{1} && map.devices.size() == 1 && map.links.empty());
    // One added by hand turns out to be at the address of another, and one without an address is no other.
    map.devices.push_back(device(7, "", "mine", "192.0.2.1"));
    map.devices.back().byHand = map.devices.back().nameByHand = true;
    map.devices.push_back(device(8, "", "switch", ""));
    map.devices.push_back(device(9, "", "switch", "0.0.0.0"));
    map.devices.push_back(device(10, "", "switch", "0.0.0.0"));
    Unite(map);
    CHECK(map.devices.size() == 4 && map.Find(1)->Name() == "mine" && map.Find(1)->byHand);
}

static void TestNetmapVlans() {
    using namespace netmap;
    int vlan = 7;
    CHECK(ParseVlan("", vlan) && vlan == 0 && ParseVlan(" 20 ", vlan) && vlan == 20 && ParseVlan("Trunk", vlan) && vlan == kTrunk && ParseVlan("4094", vlan));
    for (const char* bad : {"0", "4095", "-1", "1,2", "20a", "99999999999999999999"}) CHECK(!ParseVlan(bad, vlan));
    CHECK(VlanText(0).empty() && VlanText(20) == "VLAN 20" && VlanText(kTrunk) == "several VLANs");
    Map map;
    map.devices.resize(3);
    for (int i = 0; i < 3; ++i) map.devices[static_cast<size_t>(i)].id = i + 1;
    Link mine{1, 2};
    mine.vlan = kTrunk;
    SetConnection(map, mine);
    map.links.push_back({2, 1, "", "", Medium::Copper, 0, "snmp:2", 20});
    map.links.push_back({2, 3, "", "", Medium::Unknown, 0, "snmp:2", 30});
    CHECK(map.Shown().size() == 2 && map.Shown()[0].vlan == kTrunk && map.Between(1, 2, false).vlan == 20 && map.Shown()[1].vlan == 30);
    Json saved = Json::MakeObject(), odd;
    MapToJson(map, saved);
    CHECK(MapFromJson(saved).links == map.links);
    Json::Parse(R"({"devices": [{"id": 1}, {"id": 2}], "links": [{"from": 1, "to": 2, "vlan": 4095}, {"from": 1, "to": 2, "vlan": "20"}, {"from": 1, "to": 2, "vlan": -1}]})", odd);
    for (const Link& l : MapFromJson(odd).links) CHECK(l.vlan == 0);

    // What a switch says: port 1 is in VLAN 20 alone, port 2 has 20 without a tag and 30 with, port 9 nothing but its own.
    const auto join = [](Oid a, const Oid& b) { a.insert(a.end(), b.begin(), b.end()); return a; };
    const Oid bridge = {1, 3, 6, 1, 2, 1, 17};
    const auto mac = [](uint32_t n) { return Oid{2, 0, 0, 0, 0, n}; };
    std::vector<VarBind> ports;
    for (const uint32_t n : {1u, 2u, 9u}) {
        ports.push_back({join(bridge, {1, 4, 1, 2, n}), 2, "", 100 + static_cast<int>(n)});
        ports.push_back({join(join(bridge, {4, 3, 1, 2}), mac(n)), 2, "", static_cast<int>(n)});
        ports.push_back({join(bridge, {7, 1, 4, 5, 1, 1, n}), 0x42, "", n == 9 ? 1 : 20});
    }
    const auto vlans = [&](bool lists, bool untagged) {
        std::vector<VarBind> said = ports;
        for (const Oid& table : {Oid{7, 1, 4, 2, 1, 4, 0}, Oid{7, 1, 4, 3, 1, 2}}) {
            Oid without = table;
            without[4] = 1;
            without[5] = table[3] == 2 ? 5u : 4u;
            if (!lists) continue;
            const auto row = [&](const Oid& column, uint32_t number, const std::string& bits) { said.push_back({join(join(bridge, column), {number}), 4, bits, 0}); };
            row(table, 1, std::string("\x00\x80", 2));
            row(table, 20, "\xC0");
            row(table, 30, "\x40");
            if (!untagged) continue;
            row(without, 1, std::string("\x00\x80", 2));
            row(without, 20, "\xC0");
            row(without, 30, std::string("\x00", 1));
        }
        std::vector<int> out;
        for (const SeenPort& p : ReadFacts(said).ports) out.push_back(p.vlan);
        return out;
    };
    CHECK(vlans(true, true) == (std::vector<int>{20, kTrunk, 1}));
    CHECK(vlans(false, false) == (std::vector<int>{0, 0, 0}) && vlans(true, false) == (std::vector<int>{0, 0, 0}));  // can't tell a trunk
    std::vector<Listed> clients;
    Page page;
    std::string error;
    CHECK(ReadOmadaClients(R"({"errorCode":0,"result":{"totalRows":3,"data":[{"mac":"02-00-00-00-00-01","vid":20},{"mac":"02-00-00-00-00-02","vid":0},{"mac":"02-00-00-00-00-03","vid":9999}]}})",
                           clients, page, error) && clients.size() == 3 && clients[0].vlan == 20 && !clients[1].vlan && !clients[2].vlan);

    // TP-Link's own tables, as a T1600G-28TS gives them: the ports by name, and every port's own VLAN left at 1.
    const Oid tpPorts = {1, 3, 6, 1, 4, 1, 11863, 6, 14, 1, 1, 1, 1}, tpVlans = {1, 3, 6, 1, 4, 1, 11863, 6, 14, 1, 2, 1, 1};
    const auto put = [](std::vector<VarBind>& to, Oid at, std::initializer_list<uint32_t> more, const std::string& text, int64_t n = 0) {
        at.insert(at.end(), more);
        to.push_back({at, static_cast<uint8_t>(text.empty() ? 2 : 4), text, n});
    };
    std::vector<VarBind> tp;
    for (uint32_t port = 1; port <= 8; ++port) {
        put(tp, tpPorts, {1, 49152 + port}, "1/0/" + std::to_string(port));
        put(tp, tpPorts, {3, 49152 + port}, "", port == 8 ? 40 : 1);
        put(tp, {1, 3, 6, 1, 2, 1, 17, 1, 4, 1, 2}, {port}, "", 49152 + port);
        put(tp, {1, 3, 6, 1, 2, 1, 17, 4, 3, 1, 2}, {2, 0, 0, 0, 0, port}, "", port);
    }
    put(tp, tpVlans, {3, 2}, "1/0/5-6,1/0/25,LAG1,LAG3-4");
    put(tp, tpVlans, {3, 254}, "1/0/25, 1/0/4 - 1/0/5,-,,1/0/x-9,1/0/9999999999-3");
    put(tp, tpVlans, {4, 1}, "1/0/3-7,LAG1-4");
    put(tp, tpVlans, {4, 2}, "1/0/1-2");
    std::vector<int> onPorts;
    for (const SeenPort& p : ReadFacts(tp).ports) onPorts.push_back(p.vlan);
    CHECK(onPorts == (std::vector<int>{2, 2, 1, kTrunk, kTrunk, kTrunk, 1, 40}));
    CHECK(VendorRoots({{{1, 3, 6, 1, 2, 1, 1, 2, 0}, 6, "1.3.6.1.4.1.11863.5.33", 0}}).size() == 4);
    CHECK(VendorRoots({{{1, 3, 6, 1, 2, 1, 1, 2, 0}, 6, "1.3.6.1.4.1.118630.1", 0}}).empty() && VendorRoots({}).empty());
}

static void TestNetmapNames() {
    using namespace netmap;
    Map map;
    const auto device = [&](int id, const char* lookup, const char* host) {
        Device d;
        d.id = id;
        d.lookup = lookup;
        d.host = host;
        d.positioned = true;
        map.devices.push_back(d);
    };
    device(1, "nas", "nas.local");
    device(2, "", "192.0.2.9");
    Report r;
    r.devices = {{"Tower", "192.0.2.7", "", "", Kind::Unknown, true, "nas"}, {"shop.example.com", "192.0.2.8"}, {"twin", "192.0.2.5"}, {"", "192.0.2.6", "", "", Kind::Unknown, true, "TWIN"}};
    using Names = std::map<std::string, std::string>;
    // Of several addresses, the one that is on the map or reported; otherwise the first.
    CHECK(ChooseAddresses(map, {}, {"nas.local"}, {{"nas.local", {"10.0.0.1", "192.0.2.9"}}}) == (Names{{"nas.local", "192.0.2.9"}}));
    CHECK(ChooseAddresses(map, {r}, {"a"}, {{"a", {"10.0.0.1", "192.0.2.7"}}}) == (Names{{"a", "192.0.2.7"}}));
    CHECK(ChooseAddresses(map, {}, {"a"}, {{"a", {"10.0.0.1", "10.0.0.2"}}}) == (Names{{"a", "10.0.0.1"}}));
    // One that isn't found is what calls itself so, if only one does and it is a name of the local network.
    CHECK(ChooseAddresses(map, {r}, {"NAS.local", "nas", "twin.lan", "shop.example.com", "none"}, {}) == (Names{{"NAS.local", "192.0.2.7"}, {"nas", "192.0.2.7"}}));
    // They become one, which keeps its connections, also when the list is read again without looking up.
    device(3, "", "192.0.2.1");
    map.links = {{3, 2, "gi1"}};
    const std::vector<LookupHost> hosts = {{"nas", "nas.local"}, {"nas web", "192.0.2.9"}};
    Unite(map, {{"nas.local", "192.0.2.9"}});
    CHECK(map.devices.size() == 2 && map.links.size() == 1 && map.links[0].Joins(1, 3));
    SyncLookup(map, {hosts[0]});
    CHECK(map.devices.size() == 2 && map.links.size() == 1);
}

static void TestNetmapLines() {
    using namespace netmap;
    // How large a switch is.
    Map one;
    const auto ports = [&](const char* details, const char* port) {
        one = {};
        one.devices.resize(2);
        one.devices[0].id = 1;
        one.devices[0].kind = Kind::Switch;
        one.devices[0].details = details;
        one.devices[1].id = 2;
        one.links = {{1, 2, port}};
        return Boxes(one, one.Shown()).at(1);
    };
    CHECK(ports("Omada 24-Port 2.5GBASE-T L2+ Managed Switch with 4 10GE SFP+ Slots", "").ports == 28);
    CHECK(ports("Omada 6-Port 10GE L2+ Managed Switch with 4-Port PoE++", "").ports == 6 && ports("8-port switch, 2 SFP", "").ports == 10);
    CHECK(ports("ES210GP", "port 9").ports == 10 && ports("", "").ports == 8 && ports("", "GigabitEthernet1/0/30").ports == 48);
    CHECK(ports("8-port switch", "port 12").ports == 12 && ports("99-port 99 sfp", "port 999").ports == kMostSockets && ports("port sfp -port", "").ports == 8);
    CHECK(ports("48-port", "").halfWidth > ports("24-port", "").halfWidth && ports("24-port", "").halfWidth > ports("8-port", "").halfWidth);
    CHECK(PortNumber("GigabitEthernet1/0/4") == 4 && PortNumber("Gi0/7") == 7 && PortNumber("Port6") == 6 && PortNumber("12") == 12 && PortNumber("eth0") == 0 &&
          PortNumber("GigabitEthernet2/0/4") == 0 && PortNumber("") == 0);
    // Networks of all shapes, without a ring: arranged, no line is in the way of another or of a device.
    std::mt19937 random(7);
    const auto upTo = [&](int n) { return static_cast<int>(random() % static_cast<unsigned>(n)); };
    for (int run = 0; run < 150; ++run) {
        Map map;
        const int count = 2 + upTo(run % 10 == 0 ? 150 : 60), hubs = 1 + upTo(12);
        for (int i = 1; i <= count; ++i) {
            Device d;
            d.id = i;
            d.host = "h";
            constexpr Kind kinds[] = {Kind::Router, Kind::Switch, Kind::Switch, Kind::AccessPoint, Kind::Server, Kind::Unknown};
            d.kind = i <= hubs ? kinds[upTo(6)] : upTo(12) ? Kind::Unknown : Kind::Switch;
            if (upTo(2)) d.details = std::to_string(5 + upTo(44)) + "-port";
            map.devices.push_back(d);
            if (i == 1 || !upTo(15)) continue;  // some on their own, or the first of a network of their own
            Link l{i, 1 + upTo(std::min(i - 1, hubs))};
            if (upTo(2)) std::swap(l.from, l.to);
            if (upTo(2)) l.port = "port " + std::to_string(1 + upTo(30));
            l.medium = static_cast<Medium>(upTo(4));
            l.speed = upTo(3) * 1000;
            l.vlan = upTo(4) * 10;
            map.links.push_back(l);
        }
        Place(map, Arrange::All);
        const int tangles = NetmapTangles(map);
        if (tangles) std::printf("network %d of %d devices: %d tangles\n", run, count, tangles);
        CHECK(tangles == 0 && Routes(map).size() == map.links.size());
        const auto boxes = Boxes(map, map.Shown());
        for (const auto& [a, p] : boxes)
            for (const auto& [b, q] : boxes)
                if (a < b) CHECK(std::abs(p.x - q.x) >= p.halfWidth + q.halfWidth || std::abs(p.y - q.y) >= p.under + q.up);
    }
    // Between two beside each other, around the one in the middle.
    Map beside;
    for (int i = 1; i <= 3; ++i) {
        Device d;
        d.id = i;
        d.x = i * 200;
        beside.devices.push_back(d);
    }
    beside.links = {{1, 3}};
    CHECK(NetmapTangles(beside) == 0 && Routes(beside)[0].points.size() == 4);
    beside.links = {{2, 1}};
    CHECK(NetmapTangles(beside) == 0 && Routes(beside)[0].points.size() == 2);
    // Two devices with a line each down into a third: a gap between those too.
    beside = {};
    beside.devices.resize(3);
    for (int i = 0; i < 3; ++i) {
        Device& d = beside.devices[static_cast<size_t>(i)];
        d.id = i + 1;
        d.x = i * 300 - 300;
        d.y = i == 1 ? 300 : 0;
    }
    beside.links = {{1, 2}, {3, 2, "", "", Medium::Copper}};
    CHECK(NetmapTangles(beside) == 0 && std::abs(Routes(beside)[0].points.back().x - Routes(beside)[1].points.back().x) >= 17);
    // Wherever they are put by hand, a line goes from the one to the other.
    for (int run = 0; run < 200; ++run) {
        Map map;
        for (int i = 1; i <= 8; ++i) {
            Device d;
            d.id = i;
            d.kind = i < 4 ? Kind::Switch : Kind::Unknown;
            d.x = upTo(5) * 40;
            d.y = upTo(5) * 40;
            map.devices.push_back(d);
            for (int j = 1; j < i; ++j)
                if (upTo(2)) map.links.push_back({i, j});
        }
        const auto boxes = Boxes(map, map.Shown());
        for (const Route& r : Routes(map)) {
            CHECK(r.points.size() >= 2);
            const auto at = [&](const Spot& s, int id) {
                const Box& b = boxes.at(id);
                return std::abs(s.x - b.x) <= b.halfWidth + 0.01 && std::abs(s.y - b.y) <= b.up + 0.01;
            };
            CHECK(at(r.points.front(), r.link.from) && at(r.points.back(), r.link.to));
            for (size_t i = 1; i < r.points.size(); ++i) CHECK(std::abs(r.points[i].x - r.points[i - 1].x) < 0.01 || std::abs(r.points[i].y - r.points[i - 1].y) < 0.01);
        }
    }
}

static void TestNetmapArranging() {
    using namespace netmap;
    Map map;
    for (int i = 1; i <= 60; ++i) {
        Device d;
        d.id = i;
        d.byHand = true;
        d.kind = i == 5 ? Kind::Router : i == 6 || i == 7 ? Kind::Switch : Kind::Unknown;
        map.devices.push_back(d);
    }
    Connect(map, 6, 5);
    Connect(map, 7, 5);
    Connect(map, 6, 7);  // round in a ring
    for (int i = 8; i <= 40; ++i) Connect(map, i % 2 ? 6 : 7, i);
    const auto apart = [&] {
        for (const Device& a : map.devices)
            for (const Device& b : map.devices)
                if (a.id < b.id && std::abs(a.x - b.x) < kCellWidth * 0.7 && std::abs(a.y - b.y) < kCellHeight * 0.7) return false;
        return std::all_of(map.devices.begin(), map.devices.end(), [](const Device& d) { return d.positioned; });
    };
    Place(map, Arrange::Missing);
    CHECK(apart() && map.Find(5)->y < map.Find(6)->y && map.Find(6)->y == map.Find(7)->y && map.Find(8)->y > map.Find(7)->y && map.Find(50)->y > map.Find(40)->y);
    // What was placed by hand stays, and nothing is put on top of it.
    const Map before = map;
    Device* moved = map.Find(8);
    moved->x = map.Find(5)->x;
    moved->y = map.Find(5)->y;
    moved->placed = true;
    const double x = moved->x, y = moved->y;
    Place(map, Arrange::Missing);
    CHECK(map.Find(5)->x == x && map.Find(8)->x == x);  // neither is without a place
    Place(map, Arrange::Automatic);
    CHECK(map.Find(8)->x == x && map.Find(8)->y == y && map.Find(8)->placed && apart());
    Place(map, Arrange::All);
    CHECK(map == before);
    map = {};
    Place(map, Arrange::All);
    // A long chain, and as many as there can be.
    for (int i = 1; i <= static_cast<int>(kMostDevices); ++i) {
        Device d;
        d.id = i;
        map.devices.push_back(d);
        if (i > 1) map.links.push_back({i - 1, i});
    }
    Place(map, Arrange::Missing);
    CHECK(map.devices.back().positioned && std::abs(map.devices.back().y) <= 100000);
}

// What a switch sees on its ports says the port and speed of what is known to be connected to it, and connects nothing.
static void TestNetmapPorts() {
    using namespace netmap;
    const auto mac = [](uint32_t n) { return Oid{2, 0, 0, 0, 0, n}; };
    const auto join = [](Oid a, const Oid& b) { a.insert(a.end(), b.begin(), b.end()); return a; };
    const Oid table = {1, 3, 6, 1, 2, 1, 17, 4, 3, 1, 2};
    std::vector<VarBind> said = {{{1, 3, 6, 1, 2, 1, 31, 1, 1, 1, 1, 49177}, 4, "ten-gigabitEthernet 1/0/25", 0},
                                 {{1, 3, 6, 1, 2, 1, 31, 1, 1, 1, 15, 49177}, 0x42, "", 10000},
                                 {{1, 3, 6, 1, 2, 1, 17, 1, 4, 1, 2, 25}, 2, "", 49177}};
    for (uint32_t n = 2; n <= 4; ++n) said.push_back({join(table, mac(n)), 2, "", 25});
    const Facts facts = ReadFacts(said);
    CHECK(facts.learned.empty() && facts.ports.size() == 3 && facts.ports[0].speed == 10000);
    Map map;
    for (int id = 1; id <= 4; ++id) {
        Device d;
        d.id = id;
        d.byHand = true;
        d.mac = "02:00:00:00:00:0" + std::to_string(id);
        d.snmp = id == 1;
        map.devices.push_back(d);
    }
    Connect(map, 2, 1);
    Connect(map, 2, 3);  // 3 is behind 2, and 4 isn't known to be connected
    const Report report = SnmpReport(1, facts, {});
    for (int again = 0; again < 2; ++again) {
        Apply(map, report, {}, true);
        ApplyPorts(map, report);
        CHECK(map.Shown().size() == 2 && map.links.size() == 3);
        const Link l = map.Between(1, 2, false);
        CHECK(l.speed == 10000 && l.PortOf(1) == "ten-gigabitEthernet 1/0/25" && l.PortOf(2).empty());
        CHECK(map.Between(2, 3, false).speed == 0);
    }
}

// As a real Omada controller and its switches have it: a neighbour that says only its name, and clients listed on the
// port that leads to another switch.
static void TestNetmapUplinks() {
    using namespace netmap;
    const auto mac = [](int n) { return "02:00:00:00:00:0" + std::to_string(n); };
    Report home;
    home.source = "controller:Home";
    home.devices = {{"core", "192.0.2.1", mac(1), "", Kind::Switch, false}, {"front", "192.0.2.2", mac(2), "", Kind::Switch, false},
                    {"desk", "192.0.2.3", mac(3), "", Kind::Switch, false}, {"cam", "192.0.2.4", mac(4), "", Kind::Camera, true},
                    {"pc", "192.0.2.5", mac(5), "", Kind::Computer, true},  {"tv", "192.0.2.6", mac(6), "", Kind::Tv, true},
                    {"old switch", "192.0.2.7", mac(7), "", Kind::Switch, true}, {"far", "192.0.2.8", mac(8), "", Kind::Computer, true}};
    home.links = {{0, 1, "port 28"}, {0, 2, "port 27"}, {1, 3, "port 6"}, {1, 4, "port 6"}, {1, 5, "port 4"}, {1, 6, "port 6"}, {1, 7, "port 6"}};
    Report front;
    front.source = SnmpSource(2);
    front.self = 2;
    front.devices = {{"front", "", mac(2), "", Kind::Switch, false}, {"Core", "", "", "Linux", Kind::Server, false}};
    front.links = {{0, 1, "Port6", "ten-gigabitEthernet 1/0/28", Medium::Fibre, 10000}};
    front.ports = {{mac(4), "ten-gigabitEthernet 1/0/6"}, {mac(6), "ten-gigabitEthernet 1/0/4"}};
    Report core;
    core.source = SnmpSource(1);
    core.self = 1;
    core.devices = {{"core", "", mac(1), "", Kind::Switch, false}};
    core.ports = {{mac(4), "two-gigabitEthernet 1/0/9", Medium::Copper, 1000}, {mac(5), "ten-gigabitEthernet 1/0/27"},
                  {mac(7), "two-gigabitEthernet 1/0/15"}, {mac(8), "ten-gigabitEthernet 1/0/28"}};
    Map map;
    const auto refresh = [&] {
        std::vector<Applied> applied;
        for (const Report* r : {&home, &core, &front}) applied.push_back({r, Apply(map, *r, {}, true)});
        FollowUplinks(map, applied);
        for (const Report* r : {&core, &front}) ApplyPorts(map, *r);
    };
    for (int again = 0; again < 2; ++again) {
        refresh();
        CHECK(map.devices.size() == 8 && map.Find(1)->kind == Kind::Switch && map.Find(1)->mac == mac(1));
        const auto joined = [&](int a, int b) {
            const auto shown = map.Shown();
            return std::any_of(shown.begin(), shown.end(), [&](const Link& l) { return l.Joins(a, b); });
        };
        CHECK(joined(1, 2) && map.Between(1, 2, false).medium == Medium::Fibre);
        CHECK(joined(1, 4) && !joined(2, 4) && map.Between(1, 4, false).speed == 1000);  // on the switch behind port 6
        CHECK(joined(3, 5) && !joined(2, 5) && !joined(1, 5));                           // and on the one behind that
        CHECK(joined(2, 6) && joined(1, 7) && !joined(2, 7));
        CHECK(joined(2, 8) && !joined(1, 8));  // each has it behind the other
        CHECK(map.Shown().size() == 7);
    }
    // One connected by hand stays there; and of two with the name, neither is taken for the neighbour.
    Connect(map, 2, 4);
    refresh();
    CHECK(map.Between(2, 4, false).port == "port 6" && map.Between(1, 4, false).port.empty());
    Device other;
    other.id = 20;
    other.name = "core";
    other.host = "192.0.2.20";
    other.byHand = true;
    map.devices.push_back(other);
    refresh();
    CHECK(map.devices.size() == 10);
}

// Devices that don't answer as the RFCs have it: one that ignores questions for many values, sends an empty OID, and has
// nothing to say about one part.
static void TestNetmapSnmpAgent() {
    using namespace netmap;
    WSADATA data{};
    CHECK(WSAStartup(MAKEWORD(2, 2), &data) == 0);
    const SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    sockaddr_in at{};
    at.sin_family = AF_INET;
    at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int size = sizeof(at);
    CHECK(bind(s, reinterpret_cast<sockaddr*>(&at), size) == 0 && getsockname(s, reinterpret_cast<sockaddr*>(&at), &size) == 0);
    const Oid quiet = {1, 3, 6, 1, 2, 1, 17, 7, 1, 2, 2, 1, 2};
    std::atomic<int> many{0};
    std::thread agent([&] {
        const std::vector<VarBind> tree = {{{1, 3, 6, 1, 2, 1, 1, 1, 0}, 4, "A switch", 0},
                                           {{1, 3, 6, 1, 2, 1, 1, 2, 0}, 6, "", 0},
                                           {{1, 3, 6, 1, 2, 1, 1, 5, 0}, 4, "sw-slow", 0}};
        char buffer[2048];
        for (;;) {
            sockaddr_in who{};
            int length = sizeof(who);
            const int got = recvfrom(s, buffer, sizeof(buffer), 0, reinterpret_cast<sockaddr*>(&who), &length);
            if (got <= 0) return;
            Pdu ask, answer;
            if (!DecodeV2(std::string_view(buffer, static_cast<size_t>(got)), "c", ask) || ask.values.size() != 1) continue;
            if (ask.type != 0xA1) {
                ++many;
                continue;
            }
            if (ask.values[0].oid == quiet) continue;
            answer.type = 0xA2;
            answer.id = ask.id;
            const auto next = std::find_if(tree.begin(), tree.end(), [&](const VarBind& v) { return ask.values[0].oid < v.oid; });
            answer.values.push_back(next == tree.end() ? VarBind{ask.values[0].oid, 0x82, "", 0} : *next);
            const std::string message = EncodeV2("c", answer);
            sendto(s, message.data(), static_cast<int>(message.size()), 0, reinterpret_cast<sockaddr*>(&who), length);
        }
    });
    SnmpLogin login;
    login.community = "c";
    std::atomic<bool> stop{false};
    Facts facts;
    std::string error;
    CHECK(AskSnmp("127.0.0.1", ntohs(at.sin_port), login, stop, facts, error));
    CHECK(facts.name == "sw-slow" && facts.description == "A switch");
    CHECK(many == 2);  // and then no more
    CHECK(error.find("1.3.6.1.2.1.17.7.1.2.2.1.2)") != std::string::npos);
    closesocket(s);
    agent.join();
    WSACleanup();
}

static void TestNetmapSnmp() {
    using namespace netmap;
    const auto hex = [](const std::string& bytes) {
        std::string out;
        char two[3];
        for (const char c : bytes) {
            std::snprintf(two, sizeof(two), "%02x", static_cast<unsigned char>(c));
            out += two;
        }
        return out;
    };
    // RFC 3414, A.3.1 and A.3.2.
    const std::string engineId = std::string(11, '\0') + '\x02';
    CHECK(hex(PasswordToKey(Auth::Md5, "maplesyrup", engineId)) == "526f5eed9fcce26f8964c2930787d82b");
    CHECK(hex(PasswordToKey(Auth::Sha1, "maplesyrup", engineId)) == "6695febc9288e36282235fc7151f128497b38f3f");
    CHECK(PasswordToKey(Auth::Sha256, "maplesyrup", engineId).size() == 32 && PasswordToKey(Auth::Sha512, "maplesyrup", engineId).size() == 64);
    CHECK(PasswordToKey(Auth::Sha1, "short", engineId).empty() && PasswordToKey(Auth::None, "maplesyrup", engineId).empty());

    Pdu ask;
    ask.type = 0xA5;
    ask.id = 0x12345678;
    ask.index = 25;
    ask.values.push_back({{1, 3, 6, 1, 2, 1, 1}, 5, "", 0});
    // As another SNMP library writes it.
    CHECK(hex(EncodeV2("public", ask)) == "302702010104067075626c6963a51a0204123456780201000201" "19300c300a06062b060102010105" "00");
    Pdu answer;
    answer.type = 0xA2;
    answer.id = 7;
    answer.values = {{{1, 3, 6, 1, 2, 1, 1, 5, 0}, 4, "sw", 0}, {{1, 3, 6, 1, 2, 1, 1, 7, 0}, 2, "", -300}, {{2, 100, 4294967295u}, 0x42, "", 4294967295},
                     {{1, 3, 6, 1, 9}, 0x82, "", 0}, {{1, 3, 6, 1, 10}, 0x40, std::string("\xC0\0\x02\x01", 4), 0}};
    Pdu got;
    const std::string plain = EncodeV2("secret", answer);
    CHECK(DecodeV2(plain, "secret", got) && got == answer && !DecodeV2(plain, "other", got));
    for (size_t i = 0; i < plain.size(); ++i) CHECK(!DecodeV2(std::string_view(plain).substr(0, i), "secret", got));

    for (const Auth auth : {Auth::None, Auth::Md5, Auth::Sha1, Auth::Sha256, Auth::Sha512})
        for (const Privacy privacy : {Privacy::None, Privacy::Des, Privacy::Aes}) {
            if (auth == Auth::None && privacy != Privacy::None) continue;
            SnmpLogin login{3, "", "reader", auth, privacy, "authentic pass", "private pass"};
            Engine engine{"\x80\x01\x02\x03\x04\x05\x06", 3, 1000, "", ""}, from;
            std::string error;
            int32_t id = 0;
            bool isSigned = false;
            CHECK(MakeKeys(login, engine, error) && error.empty());
            const std::string message = EncodeV3(login, engine, 99, answer, 0x0102030405060708ull);
            CHECK(DecodeV3(message, login, engine, got, id, from, isSigned) == V3::Ok && got == answer && id == 99 && from.time == 1000 && isSigned == (auth != Auth::None));
            CHECK((message.find("sw") == std::string::npos) == (privacy != Privacy::None));
            if (auth == Auth::None) continue;
            // Anything changed on the way, or signed with another password, isn't taken; nor is an answer without a signature.
            for (size_t i = 0; i < message.size(); ++i) {
                std::string changed = message;
                changed[i] = static_cast<char>(changed[i] ^ 0x10);
                CHECK(DecodeV3(changed, login, engine, got, id, from, isSigned) != V3::Ok);
            }
            Engine open = engine, wrong = engine;
            open.authKey.clear();
            open.privacyKey.clear();
            CHECK(DecodeV3(EncodeV3(login, open, 99, answer, 1), login, engine, got, id, from, isSigned) == V3::NotAuthentic);
            wrong.authKey[0] = static_cast<char>(wrong.authKey[0] ^ 1);
            CHECK(DecodeV3(message, login, wrong, got, id, from, isSigned) == V3::NotAuthentic);
            Pdu report;
            report.type = 0xA8;
            CHECK(DecodeV3(EncodeV3(login, open, 99, report, 1), login, engine, got, id, from, isSigned) == V3::Ok && !isSigned);
        }
    SnmpLogin login{3, "", "reader", Auth::Sha1, Privacy::Aes, "long enough", "short"};
    Engine engine{"12345", 0, 0, "", ""};
    std::string error;
    CHECK(!MakeKeys(login, engine, error) && error.find("privacy password") != std::string::npos);

    // A switch: its name, a neighbour each by LLDP and CDP, one computer alone on a port, and an uplink with several.
    const std::string mac1("\x02\0\0\0\0\x01", 6), mac2("\x02\0\0\0\0\x02", 6), mac3("\x02\0\0\0\0\x03", 6);
    const auto with = [](Oid oid, std::initializer_list<uint32_t> more) {
        oid.insert(oid.end(), more);
        return oid;
    };
    const Oid lldp = {1, 0, 8802, 1, 1, 2, 1, 4, 1, 1}, lldpAddress = {1, 0, 8802, 1, 1, 2, 1, 4, 2, 1}, local = {1, 0, 8802, 1, 1, 2, 1, 3},
              fdb = {1, 3, 6, 1, 2, 1, 17, 4, 3, 1, 2}, cdp = {1, 3, 6, 1, 4, 1, 9, 9, 23, 1, 2, 1, 1}, names = {1, 3, 6, 1, 2, 1, 31, 1, 1, 1, 1},
              ports = {1, 3, 6, 1, 2, 1, 17, 1, 4, 1, 2}, arp = {1, 3, 6, 1, 2, 1, 4, 22, 1, 2};
    const std::vector<VarBind> values = {
        {{1, 3, 6, 1, 2, 1, 1, 1, 0}, 4, "JetStream 8-Port Switch", 0}, {{1, 3, 6, 1, 2, 1, 1, 5, 0}, 4, "sw-1\n", 0},
        {with(local, {2, 0}), 4, mac1, 0}, {with(local, {7, 1, 4, 1}), 4, "gi1", 0},
        {with(names, {101}), 4, "gi1", 0}, {with(names, {102}), 4, "gi2", 0}, {with(names, {103}), 4, "gi3", 0}, {with(names, {104}), 4, "gi4", 0},
        {with(ports, {1}), 2, "", 101}, {with(ports, {2}), 2, "", 102}, {with(ports, {3}), 2, "", 103}, {with(ports, {4}), 2, "", 104},
        {with(lldp, {5, 0, 1, 1}), 4, mac2, 0}, {with(lldp, {9, 0, 1, 1}), 4, "ap-hall", 0}, {with(lldp, {12, 0, 1, 1}), 4, "\x30", 0},
        {with(lldpAddress, {3, 0, 1, 1, 1, 4, 192, 0, 2, 7}), 2, "", 1},
        {with(cdp, {4, 104, 1}), 4, std::string("\xC0\0\x02\x08", 4), 0}, {with(cdp, {6, 104, 1}), 4, "rtr", 0}, {with(cdp, {8, 104, 1}), 4, "a router", 0},
        {with(fdb, {2, 0, 0, 0, 0, 2}), 2, "", 1}, {with(fdb, {2, 0, 0, 0, 0, 3}), 2, "", 2},
        {with(fdb, {2, 0, 0, 0, 0, 4}), 2, "", 3}, {with(fdb, {2, 0, 0, 0, 0, 5}), 2, "", 3},
        {with(arp, {1, 192, 0, 2, 30}), 4, mac3, 0},
    };
    const Facts facts = ReadFacts(values);
    CHECK(facts.name == "sw-1" && facts.kind == Kind::Switch && facts.mac == "02:00:00:00:00:01" && facts.neighbours.size() == 2);
    CHECK((facts.neighbours[0] == Neighbour{"gi1", "ap-hall", "", "02:00:00:00:00:02", "192.0.2.7", Kind::AccessPoint}));
    CHECK((facts.neighbours[1] == Neighbour{"gi4", "rtr", "a router", "", "192.0.2.8", Kind::Router}));
    CHECK((facts.learned == std::vector<Learned>{{"gi2", "02:00:00:00:00:03"}}));
    const Report report = SnmpReport(4, facts, facts.addresses);
    CHECK(report.links[0].medium == Medium::Unknown && report.links[0].speed == 0 && report.links[0].farPort.empty());

    // With what its interfaces say: their speed (ifHighSpeed first), what they run over, and the ports at the other end.
    const Oid types = {1, 3, 6, 1, 2, 1, 2, 2, 1, 3}, speeds = {1, 3, 6, 1, 2, 1, 2, 2, 1, 5}, high = {1, 3, 6, 1, 2, 1, 31, 1, 1, 1, 15},
              mau = {1, 3, 6, 1, 2, 1, 26, 2, 1, 1, 3}, lldpMau = {1, 0, 8802, 1, 1, 2, 1, 5, 4623, 1, 2, 1, 1, 4};
    std::vector<VarBind> more = values;
    more.insert(more.end(), {{with(lldp, {6, 0, 1, 1}), 2, "", 5}, {with(lldp, {7, 0, 1, 1}), 4, "eth0", 0}, {with(lldp, {8, 0, 1, 1}), 4, "uplink", 0},
                             {with(cdp, {7, 104, 1}), 4, "GigabitEthernet0/1", 0},
                             {with(types, {101}), 2, "", 6}, {with(types, {102}), 2, "", 71}, {with(types, {104}), 2, "", 6},
                             {with(speeds, {101}), 0x42, "", 4294967295}, {with(speeds, {102}), 0x42, "", 300000000}, {with(speeds, {104}), 0x42, "", 1000000000},
                             {with(high, {101}), 0x42, "", 10000}, {with(mau, {104, 1}), 6, "1.3.6.1.2.1.26.4.30", 0}, {with(lldpMau, {1}), 2, "", 36}});
    const Facts full = ReadFacts(more);
    CHECK((full.neighbours[0] == Neighbour{"gi1", "ap-hall", "", "02:00:00:00:00:02", "192.0.2.7", Kind::AccessPoint, "eth0", Medium::Fibre, 10000}));
    CHECK((full.neighbours[1] == Neighbour{"gi4", "rtr", "a router", "", "192.0.2.8", Kind::Router, "GigabitEthernet0/1", Medium::Copper, 1000}));
    CHECK((full.learned == std::vector<Learned>{{"gi2", "02:00:00:00:00:03", Medium::Wireless, 300}}));
    const SeenLink first = SnmpReport(4, full, {}).links[0];
    CHECK(first.port == "gi1" && first.farPort == "eth0" && first.medium == Medium::Fibre && first.speed == 10000);
    // A MAC address for a port isn't shown, but its description is.
    more.push_back({with(lldp, {6, 0, 1, 1}), 2, "", 3});
    std::erase_if(more, [&](const VarBind& v) { return v.oid == with(lldp, {6, 0, 1, 1}) && v.number == 5; });
    std::stable_sort(more.begin(), more.end(), [](const VarBind& x, const VarBind& y) { return x.oid < y.oid; });
    CHECK(ReadFacts(more).neighbours[0].farPort == "uplink");
    for (const int type : {5, 16, 30, 54, 103, 104}) CHECK(MediumOfMau(type) == Medium::Copper);
    for (const int type : {18, 24, 26, 35, 36, 49, 74, 93}) CHECK(MediumOfMau(type) == Medium::Fibre);
    for (const int type : {-1, 0, 22, 31, 33, 58, 92, 251, 100000}) CHECK(MediumOfMau(type) == Medium::Unknown);
    CHECK(report.self == 4 && report.source == "snmp:4" && report.devices.size() == 4 && report.links.size() == 3);
    CHECK(report.devices[3].address == "192.0.2.30" && report.devices[3].client && report.links[2].port == "gi2");
    CHECK(ReadFacts({}).neighbours.empty());

    // Settings: references only, and only good ones.
    SnmpSettings s;
    s.version = 3;
    s.user = "reader";
    s.auth = Auth::Sha256;
    s.privacy = Privacy::Aes;
    s.authFrom = "vault:snmp-auth";
    s.privacyFrom = "vault:snmp-privacy";
    CHECK(SnmpSettingsError(s).empty() && SnmpSettingsFromJson(SnmpSettingsToJson(s)) == s && s.Set() && !SnmpSettings{}.Set());
    s.authFrom = "a password typed here";
    CHECK(!SnmpSettingsError(s).empty() && SnmpSettingsToJson(SnmpSettings{}).isNull());
    std::vector<std::string> warnings;
    Json bad;
    CHECK(Json::Parse(R"({"version": 1, "communityFrom": "vault:x"})", bad) && !SnmpSettingsFromJson(bad, &warnings).Set() && warnings.size() == 1);
    CHECK(Json::Parse(R"({"version": 3, "user": "u", "auth": "rot13"})", bad) && !SnmpSettingsFromJson(bad, &warnings).Set() && warnings.size() == 2);

    // Nothing there: refused at once, or given up on, and ended when told to.
    std::atomic<bool> stop{true};
    Facts none;
    SnmpLogin two;
    two.community = "c";
    CHECK(!AskSnmp("127.0.0.1", 9, two, stop, none, error) && !error.empty());
    TestNetmapSnmpAgent();
    TestNetmapPorts();
    TestNetmapUplinks();
    TestNetmapSameAddress();
    TestNetmapVlans();
    TestNetmapNames();
    TestNetmapLines();
}

static void TestNetmapControllers() {
    using namespace netmap;
    Address a;
    std::string error;
    const auto parse = [&](const char* text, Controller::Type type) { return ParseControllerAddress(text, type, a, error); };
    CHECK(parse("192.0.2.1", Controller::Type::UniFi) && a.host == "192.0.2.1" && a.port == 443 && a.path.empty());
    CHECK(parse("omada.example", Controller::Type::Omada) && a.port == 8043 && parse("HTTPS://omada.example/", Controller::Type::Omada) && a.port == 443);
    CHECK(parse("https://c.example:8443/integration/", Controller::Type::UniFi) && a.port == 8443 && a.path == "/integration");
    for (const char* bad : {"", "http://192.0.2.1", "a b", "host:0", "host:70000", "host:x", "user@host", "host/a?b=1", "host/../x", "h\r\nX: y"})
        CHECK(!parse(bad, Controller::Type::UniFi) && !error.empty());
    CHECK(!parse("host/path", Controller::Type::Omada));

    Controller c{Controller::Type::Omada, "Shop", "192.0.2.1", "abc123", "client", "vault:omada", "AB:CD"};
    CHECK(ControllerError(c, {}).empty() && !ControllerError(c, {c}).empty());
    std::vector<std::string> warnings;
    CHECK(ControllersFromJson(ControllersToJson({c}), &warnings) == std::vector<Controller>{c} && warnings.empty());
    Controller wrong = c;
    wrong.omadacId = "../x";
    CHECK(!ControllerError(wrong, {}).empty());
    wrong = c;
    wrong.secretFrom = "AK-typed-here";
    CHECK(!ControllerError(wrong, {}).empty() && ControllersFromJson(ControllersToJson({wrong}), &warnings).empty() && warnings.size() == 1);

    // UniFi: two pages of devices, each asked for its uplink, and clients.
    std::vector<std::string> asked;
    std::map<std::string, std::string> pages;
    std::string sentHeaders, sentBody;
    int statusOfAll = 200;
    const Ask ask = [&](const std::string& method, const std::string& path, const std::string& headers, const std::string& body, int& status,
                        std::string& answer, std::string&) {
        asked.push_back(method + " " + path);
        sentHeaders = headers;
        if (!body.empty()) sentBody = path.find("/uplink-info") == std::string::npos ? body : sentBody + "\n" + body;
        const auto it = pages.find(path);
        status = it == pages.end() ? 404 : statusOfAll;
        answer = it == pages.end() ? "" : it->second;
        return true;
    };
    const std::string u = "/proxy/network/integration/v1/sites";
    pages = {
        {u + "?offset=0&limit=200", R"({"offset":0,"limit":200,"count":2,"totalCount":2,"data":[{"id":"s1","name":"Default"},{"id":"../bad","name":"x"}]})"},
        {u + "/s1/devices?offset=0&limit=200", R"({"count":1,"totalCount":2,"data":[{"id":"gw","macAddress":"02:00:00:00:00:01","ipAddress":"192.0.2.1","name":"Gate","model":"UDM Pro","features":["switching","gateway"]}]})"},
        {u + "/s1/devices?offset=1&limit=200", R"({"count":1,"totalCount":2,"data":[{"id":"ap","macAddress":"02:00:00:00:00:02","ipAddress":"192.0.2.2","name":"Hall","model":"U7","features":["accessPoint"]}]})"},
        {u + "/s1/devices/gw", R"({"id":"gw","uplink":null})"},
        {u + "/s1/devices/ap", R"({"id":"ap","uplink":{"deviceId":"gw"}})"},
        {u + "/s1/clients?offset=0&limit=200", R"({"count":3,"totalCount":3,"data":[{"id":"c1","name":"iPhone","type":"WIRELESS","ipAddress":"192.0.2.50","macAddress":"02:00:00:00:00:50","uplinkDeviceId":"ap"},
            {"id":"c2","type":"VPN","name":"away"},{"id":"c3","type":"WIRED","name":"pc","macAddress":"02:00:00:00:00:51","uplinkDeviceId":"none"}]})"},
    };
    Controller unifi{Controller::Type::UniFi, "Home", "192.0.2.1", "", "", "vault:unifi", ""};
    Report r;
    CHECK(ReadController(unifi, "KEY", ask, r, error) && r.source == "controller:Home" && r.devices.size() == 4 && r.links.size() == 2);
    CHECK(sentHeaders.find("X-API-KEY: KEY\r\n") != std::string::npos && asked.size() == 6);
    CHECK(r.devices[0].kind == Kind::Router && r.devices[1].kind == Kind::AccessPoint && r.devices[2].kind == Kind::Phone && r.devices[2].client);
    CHECK(r.links[0].from == 0 && r.links[0].to == 1 && r.links[0].medium == Medium::Unknown && r.links[1].from == 1 && r.links[1].to == 2 && r.links[1].medium == Medium::Wireless);
    CHECK(!ReadController(unifi, "KEY\r\nHost: x", ask, r, error) && !ReadController(unifi, "", ask, r, error));
    // The port of a device with one in use is its uplink's; with two, it isn't known which is.
    const std::string port = R"({"idx":5,"state":"UP","connector":"RJ45","speedMbps":1000})", sfp = R"({"idx":6,"state":"UP","connector":"SFPPLUS","speedMbps":10000})";
    const auto withPorts = [&](const std::string& ports) {
        pages[u + "/s1/devices/ap"] = R"({"id":"ap","uplink":{"deviceId":"gw"},"interfaces":{"ports":[{"idx":1,"state":"DOWN","connector":"RJ45"},)" + ports + "]}}";
        return ReadController(unifi, "KEY", ask, r, error) ? r.links[0] : SeenLink{};
    };
    SeenLink up = withPorts(port);
    CHECK(up.farPort == "port 5" && up.port.empty() && up.speed == 1000 && up.medium == Medium::Copper);
    up = withPorts(sfp);
    CHECK(up.farPort == "port 6" && up.speed == 10000 && up.medium == Medium::Unknown);
    up = withPorts(port + "," + sfp);
    CHECK(up.to == 1 && up.farPort.empty() && up.speed == 0 && up.medium == Medium::Unknown);
    up = withPorts(R"({"idx":-1,"state":"UP","speedMbps":1e300},7)");
    CHECK(up.to == 1 && up.farPort.empty() && up.speed == 0);
    pages.erase(u + "/s1/devices/ap");  // gone since the list was read
    CHECK(ReadController(unifi, "KEY", ask, r, error) && r.links.size() == 1);
    statusOfAll = 401;
    CHECK(!ReadController(unifi, "KEY", ask, r, error) && error.find("API key") != std::string::npos);
    statusOfAll = 200;
    pages[u + "?offset=0&limit=200"] = "<html>";
    CHECK(!ReadController(unifi, "KEY", ask, r, error) && error.find("UniFi") != std::string::npos);

    // Omada: signed in with a client, or an API key.
    asked.clear();
    const std::string o = "/openapi/v1/abc123/sites";
    pages = {
        {"/openapi/authorize/token?grant_type=client_credentials", R"({"errorCode":0,"msg":"ok","result":{"accessToken":"AT-1","tokenType":"bearer","expiresIn":7200}})"},
        {o + "?page=1&pageSize=100", R"({"errorCode":0,"result":{"totalRows":1,"currentPage":1,"currentSize":1,"data":[{"siteId":"site1","name":"Shop"}]}})"},
        {o + "/site1/devices?page=1&pageSize=100", R"({"errorCode":0,"result":{"totalRows":2,"data":[{"mac":"02-00-00-00-00-01","name":"SW","type":"switch","modelName":"SG2008","ip":"192.0.2.5"},
            {"mac":"02-00-00-00-00-02","name":"AP","type":"ap","model":"EAP650","ip":"192.0.2.6","uplinkDeviceMac":"02-00-00-00-00-01","uplinkDevicePort":"3"}]}})"},
        {o + "/site1/clients?page=1&pageSize=100", R"({"errorCode":0,"result":{"totalRows":2,"data":[{"mac":"02-00-00-00-00-50","name":"02-00-00-00-00-50","hostName":"till","ip":"192.0.2.60",
            "connectDevType":"switch","switchMac":"02-00-00-00-00-01","port":7,"wireless":false},{"mac":"02-00-00-00-00-51","name":"Cam","deviceType":"ipcam","connectDevType":"ap","apMac":"02-00-00-00-00-02","wireless":true}]}})"},
    };
    CHECK(ReadController(c, "SECRET\"1", ask, r, error) && r.devices.size() == 4 && r.links.size() == 3 && asked.front().rfind("POST ", 0) == 0);
    Json body;
    CHECK(Json::Parse(sentBody.substr(0, sentBody.find('\n')), body) && body["client_secret"].asString() == "SECRET\"1" && body["omadacId"].asString() == "abc123");
    CHECK(sentHeaders.find("Authorization: AccessToken=AT-1\r\n") != std::string::npos && sentHeaders.find("SECRET") == std::string::npos);
    CHECK(r.links[0].port == "port 3" && r.links[1].port == "port 7" && r.links[2].medium == Medium::Wireless && r.devices[2].name == "till" && r.devices[3].kind == Kind::Camera);
    c.clientId.clear();
    asked.clear();
    // What the list of devices doesn't say of their uplinks is asked for them all.
    pages[o + "/site1/devices/uplink-info"] = R"({"errorCode":0,"result":[{"deviceMac":"02-00-00-00-00-02","uplinkDeviceMac":"02-00-00-00-00-09","uplinkDevicePort":9,"linkSpeed":4},
        {"deviceMac":"02-00-00-00-00-01","linkSpeed":99},{"deviceMac":7},8]})";
    CHECK(ReadController(c, "AK-1", ask, r, error) && r.links[0].port == "port 3" && r.links[0].speed == 2500 && r.links[0].medium == Medium::Unknown);
    CHECK(Json::Parse(sentBody.substr(sentBody.rfind('\n') + 1), body) && body["deviceMacs"].size() == 2 && body["deviceMacs"].at(1).asString() == "02-00-00-00-00-02");
    pages.erase(o + "/site1/devices/uplink-info");
    asked.clear();
    CHECK(ReadController(c, "AK-1", ask, r, error) && asked.size() == 7 && r.note.empty() && r.unsaid.size() == 1 && sentHeaders.find("Authorization: Bearer AK-1\r\n") != std::string::npos);
    // What neither says is asked of each: two switches and three access points, one of them in a mesh.
    const std::string none = R"({"errorCode":-1600,"msg":"Unsupported request path."})", devices = o + "/site1/devices?page=1&pageSize=100";
    const auto device = [](const std::string& n, const char* type, const char* status) {
        return R"({"mac":"02-00-00-00-00-0)" + n + R"(","name":"D)" + n + R"(","type":")" + type + R"(","status":)" + status + "}";
    };
    pages[devices] = R"({"errorCode":0,"result":{"totalRows":6,"data":[)" + device("1", "switch", "1") + "," + device("2", "ap", "1") + "," + device("3", "switch", "1") + "," +
                     device("4", "ap", "1") + "," + device("5", "ap", "1") + "," + device("6", "switch", "0") + "]}}";
    pages[o + "/site1/clients?page=1&pageSize=100"] = R"({"errorCode":0,"result":{"totalRows":0,"data":[]}})";
    pages[o + "/site1/devices/uplink-info"] = none;
    const auto linked = [&](size_t a, size_t b) -> const SeenLink* {
        for (const SeenLink& l : r.links)
            if (l.from == a && l.to == b) return &l;
        return nullptr;
    };
    // An old controller that says nothing of them: it is told of, with its reason, and the devices are there.
    CHECK(ReadController(c, "AK-1", ask, r, error) && r.devices.size() == 6 && r.links.empty());
    CHECK(r.note.find("5 of its 5 devices") != std::string::npos && r.note.find("6.0 or later can.") != std::string::npos);
    // That is only said while one of them has no connection on the map, by hand or from another source.
    Map joinedMap;
    Apply(joinedMap, r, {}, true);
    std::vector<int> own;
    for (const size_t i : r.loose)
        for (const Device& d : joinedMap.devices)
            if (d.mac == r.devices[i].mac) own.push_back(d.id);
    CHECK(r.loose.size() == 5 && own.size() == 5 && StillLoose(joinedMap, r));
    for (size_t i = 1; i < own.size(); ++i) {
        CHECK(StillLoose(joinedMap, r));
        Connect(joinedMap, own[0], own[i]);
    }
    CHECK(!StillLoose(joinedMap, r));
    Disconnect(joinedMap, own[0], own[4]);
    CHECK(StillLoose(joinedMap, r));
    // 5.13: only the access points.
    pages[o + "/site1/aps/02-00-00-00-00-02/wired-uplink"] =
        R"({"errorCode":0,"result":{"wiredUplink":{"uplinkMac":"02-00-00-00-00-01","type":"switch","rate":"1000","portType":0,"uplinkPort":"5"}}})";
    pages[o + "/site1/aps/02-00-00-00-00-04/wired-uplink"] = R"({"errorCode":0,"result":{}})";
    pages[o + "/site1/aps/02-00-00-00-00-04"] = R"({"errorCode":0,"result":{"wirelessUplink":{"uplinkMac":"02-00-00-00-00-02"}}})";
    pages[o + "/site1/aps/02-00-00-00-00-05/wired-uplink"] = R"({"errorCode":0,"result":{"wiredUplink":{"uplinkMac":"02-00-00-00-00-03","rate":"junk"}}})";
    CHECK(ReadController(c, "AK-1", ask, r, error) && r.links.size() == 3 && r.note.empty());
    CHECK(linked(0, 1) && linked(0, 1)->port == "port 5" && linked(0, 1)->speed == 1000 && linked(0, 1)->medium == Medium::Copper);
    CHECK(linked(1, 3) && linked(1, 3)->medium == Medium::Wireless && linked(2, 4) && linked(2, 4)->speed == 0 && linked(2, 4)->medium == Medium::Unknown);
    // 6.0: the switches' statistics too, whose ports are filled in from both ends. A client on a port isn't a device.
    pages[o + "/site1/stat/switches/02-00-00-00-00-01"] = R"({"errorCode":0,"result":{"ports":[{"port":8,"downlink":{"mac":"02-00-00-00-00-03"}},
        {"port":9,"downlink":{"mac":"02-00-00-00-00-77"}},{"port":5,"downlink":{"mac":"02-00-00-00-00-02"}},7]}})";
    pages[o + "/site1/stat/switches/02-00-00-00-00-03"] = none;
    // 6.1: their LLDP neighbours.
    pages[o + "/site1/switches/02-00-00-00-00-03/lldp-neighbors?page=1&pageSize=100"] =
        R"({"errorCode":0,"result":{"data":[{"portId":1,"deviceId":"02:00:00:00:00:01"},{"portId":2,"deviceId":"phone"},{"portId":4,"deviceId":"02-00-00-00-00-05"}]}})";
    CHECK(ReadController(c, "AK-1", ask, r, error) && r.links.size() == 4 && r.note.empty());
    CHECK(linked(0, 2) && linked(0, 2)->port == "port 8" && linked(0, 2)->farPort == "port 1" && linked(2, 4) && linked(2, 4)->port == "port 4");
    // VLANs that the lists don't have: from the networks and what each port carries, and of a Wi-Fi from its settings.
    const std::string page1 = "?page=1&pageSize=100", s1 = o + "/site1";
    const auto listOf = [](const std::string& rows) { return R"({"errorCode":0,"result":{"currentPage":1,"data":[)" + rows + "]}}"; };
    pages[devices] = R"({"errorCode":0,"result":{"totalRows":3,"data":[)" + device("1", "switch", "1") + R"(,{"mac":"02-00-00-00-00-02","type":"ap","uplinkDeviceMac":"02-00-00-00-00-01","uplinkDevicePort":3},
        {"mac":"02-00-00-00-00-03","type":"switch","uplinkDeviceMac":"02-00-00-00-00-01","uplinkDevicePort":4}]}})";
    const auto client = [](const char* n, const std::string& more) { return R"({"mac":"02-00-00-00-01-0)" + std::string(n) + R"(",)" + more + "}"; };
    const std::string wired = R"("connectDevType":"switch","switchMac":"02-00-00-00-00-01",)", air = R"("connectDevType":"ap","apMac":"02-00-00-00-00-02","wireless":true,)";
    pages[s1 + "/clients" + page1] = R"({"errorCode":0,"result":{"totalRows":8,"data":[)" + client("1", wired + R"("port":5,"vid":"20")") + "," + client("2", wired + R"("port":5,"networkName":"Cameras")") + "," +
        client("3", wired + R"("port":6)") + "," + client("4", wired + R"("port":4)") + "," + client("5", air + R"("ssid":"Guest")") + "," + client("6", air + R"("ssid":"Home")") + "," +
        client("7", air + R"("ssid":"Both")") + "," + client("8", wired + R"("portName":"Desk")") + "]}}";
    pages[s1 + "/lan-networks" + page1] = listOf(R"({"id":"n1","name":"Default","vlan":1},{"id":"n2","name":"Cameras","vlan":30},{"id":"n3","name":"Odd","vlan":9999},7)");
    pages[s1 + "/wireless-network/wlans" + page1] = R"({"errorCode":0,"result":[{"wlanId":"w1"},{"wlanId":"../w2"},{"wlanId":"w3"}]})";
    pages[s1 + "/wireless-network/wlans/w1/ssids" + page1] = listOf(R"({"name":"Guest","vlanEnable":true,"vlanId":50},{"name":"Home","vlanEnable":false},{"name":"Both","vlanEnable":true,"vlanId":60})");
    pages[s1 + "/wireless-network/wlans/w3/ssids" + page1] = listOf(R"({"name":"Both","vlanEnable":true,"vlanId":61})");
    pages[s1 + "/lan-profiles" + page1] = listOf(R"({"id":"all","nativeNetworkId":"n1","tagNetworkIds":["n2"]},{"id":"cams","nativeNetworkId":"n2","tagNetworkIds":[]})");
    const std::string switchPage = s1 + "/switches/02-00-00-00-00-01" + page1, overviewPage = s1 + "/switches/ports/overview" + page1;
    pages[switchPage] = R"({"errorCode":0,"result":{"ports":[{"port":3,"profileId":"all"},{"port":4,"profileId":"all"},{"port":6,"profileId":"cams"},{"port":8,"name":"Desk","profileId":"cams"},{"port":9,"profileId":"gone"}]}})";
    const auto vlans = [&] {
        std::vector<int> out;
        for (const SeenLink& l : r.links) out.push_back(l.vlan);
        return out;
    };
    const std::vector<int> all = {kTrunk, kTrunk, 20, 30, 30, kTrunk, 50, 1, 0, 30};
    CHECK(ReadController(c, "AK-1", ask, r, error) && vlans() == all && !r.unsaid.empty());
    // From 6.0 the ports are asked for all at once.
    pages.erase(switchPage);
    pages[overviewPage] = listOf(R"({"switchMac":"02-00-00-00-00-01","port":3,"nativeNetworkId":"n1","networkMode":0,"networkTagsSetting":0},{"switchMac":"02-00-00-00-00-01","port":4,"nativeNetworkId":"n1","networkMode":0,"networkTagsSetting":2},
        {"switchMac":"02-00-00-00-00-01","port":6,"nativeNetworkId":"n2","networkMode":1},{"switchMac":"02-00-00-00-00-01","port":8,"portName":"Desk","nativeNetworkId":"n2","networkMode":0,"networkTagsSetting":1},{"port":1},"x")");
    CHECK(ReadController(c, "AK-1", ask, r, error) && vlans() == all);
    // An API key that may not read the networks: what the client list says is still there, and why the rest isn't.
    pages[s1 + "/lan-networks" + page1] = R"({"errorCode":-1005,"msg":"no permission"})";
    CHECK(ReadController(c, "AK-1", ask, r, error) && vlans() == (std::vector<int>{0, 0, 20, 0, 0, 0, 0, 0, 0, 0}) && r.unsaid.size() == 1 && r.unsaid[0].find("may not read that") != std::string::npos);
    pages[o + "?page=1&pageSize=100"] = R"({"errorCode":-44211,"msg":"The API Key is Invalid."})";
    CHECK(!ReadController(c, "AK-1", ask, r, error) && error.find("refused the API key") != std::string::npos);
    pages[o + "?page=1&pageSize=100"] = R"({"errorCode":-9,"msg":"odd\r\nthing"})";
    CHECK(!ReadController(c, "AK-1", ask, r, error) && error.find("odd thing") != std::string::npos);
    // A list that never ends is ended.
    pages.clear();
    size_t count = 0;
    const Ask endless = [&](const std::string&, const std::string&, const std::string&, const std::string&, int& status, std::string& answer, std::string&) {
        ++count;
        status = 200;
        answer = R"({"totalCount":999999,"data":[{"id":"s1"}]})";
        return true;
    };
    CHECK(ReadController(unifi, "KEY", endless, r, error) && count < 100000);
}

static void TestScannerServices() {
    using namespace scan;
    const std::vector<Service>& usual = BuiltInServices();
    for (size_t i = 0; i < usual.size(); ++i) {
        CHECK(ServiceError(usual[i], usual, static_cast<int>(i)).empty());
        CHECK(i == 0 || usual[i - 1].port < usual[i].port);
    }
    CHECK(FindService(usual, 9100) && FindService(usual, 502));  // must not be asked for a web page

    CHECK(ServiceError({7022, "SSH", "ssh"}, usual, -1).empty() && ServiceError({7022, "Mine", ""}, usual, -1).empty());
    for (const Service& bad : {Service{0, "x", ""}, Service{65536, "x", ""}, Service{-1, "x", ""}, Service{7022, "", ""}, Service{7022, "  ", ""},
                               Service{7022, "a\nb", ""}, Service{7022, std::string(61, 'x'), ""}, Service{7022, "x", "serial"}, Service{22, "x", ""}})
        CHECK(!ServiceError(bad, usual, -1).empty());
    CHECK(ServiceError({21, "x", ""}, usual, 0).empty() && !ServiceError({22, "x", ""}, usual, 0).empty());  // edited in its place

    std::vector<std::string> warnings;
    CHECK(LoadServices(Json(), &warnings) == usual && warnings.empty() && ServicesToJson(usual).isNull());
    std::vector<Service> mine = usual;
    mine.erase(mine.begin());
    mine.push_back({60022, "My \"SSH\"", "ssh"});
    mine.push_back({60443, "Router", "webconsoles", true});
    Json read;
    CHECK(Json::Parse(ServicesToJson(mine).Dump(), read) && LoadServices(read, &warnings) == mine && warnings.empty());
    CHECK(LoadServices(ServicesToJson({}), &warnings).empty() && warnings.empty());  // emptied on purpose
    CHECK(Json::Parse(R"([{"port": 7022, "name": "b"}, {"port": 22, "name": "a", "plugin": "ssh"}, {"port": 22, "name": "again"}, 5,
        {"port": "22", "name": "x"}, {"port": 22.5, "name": "x"}, {"port": 1e99, "name": "x"}, {"port": 80}, {"port": 81, "name": "x", "plugin": "no"}])", read));
    CHECK(LoadServices(read, &warnings) == (std::vector<Service>{{22, "a", "ssh"}, {7022, "b", ""}}) && warnings.size() == 7);
    warnings.clear();
    CHECK(LoadServices(Json("ssh"), &warnings) == usual && warnings.size() == 1);
}

// A scan of loopback alone: a port that is open here, one that isn't, and stopping.
static void TestScannerScan() {
    using namespace scan;
    WSADATA wsa;
    CHECK(WSAStartup(MAKEWORD(2, 2), &wsa) == 0);
    const auto listener = [](int& port) {
        const SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        int size = sizeof(a);
        CHECK(bind(s, reinterpret_cast<sockaddr*>(&a), size) == 0 && listen(s, 5) == 0);
        getsockname(s, reinterpret_cast<sockaddr*>(&a), &size);
        port = ntohs(a.sin_port);
        return s;
    };
    int open = 0, closed = 0;
    const SOCKET a = listener(open), b = listener(closed);
    closesocket(b);
    const auto finish = [](const Scanner& s) {
        for (int i = 0; i < 600 && s.running(); ++i) Sleep(20);
        CHECK(!s.running());
    };
    Scanner scanner;
    scanner.Start({{"", 0x7F000001}, {"localhost", 0}}, {open, closed}, {open});
    finish(scanner);
    CHECK(scanner.done() == 6 && scanner.total() == 6 && scanner.TakeProblems().empty());
    const std::vector<Found> found = scanner.Results();
    CHECK(found.size() == 2);
    for (const Found& f : found) CHECK(f.address == 0x7F000001 && f.ports == std::vector<OpenPort>{{open}});  // listed, so not asked
    CHECK(std::count_if(found.begin(), found.end(), [](const Found& f) { return f.typed == "localhost" && f.name == "localhost"; }) == 1);

    // Not on a network of this PC's: this PC itself, an address for documents, and broadcast.
    for (uint32_t elsewhere : {0x7F000001u, 0xCB007101u, 0xFFFFFFFFu}) CHECK(!OnThisNetwork(elsewhere));

    // Closed ports alone are an answer too, and at once: they aren't waited for.
    const ULONGLONG started = GetTickCount64();
    scanner.Start({{"", 0x7F000001}}, std::vector<int>(300, closed), {});
    finish(scanner);
    CHECK(scanner.Results().size() == 1 && scanner.Results()[0].ports.empty() && GetTickCount64() - started < 5000);

    scanner.Start({{"no-such-host.invalid", 0}}, {open}, {});
    finish(scanner);
    CHECK(scanner.Results().empty() && scanner.TakeProblems().size() == 1 && scanner.TakeProblems().empty() && scanner.done() == 2);

    // Added by hand: it stays, answering or not, once, and its ports can be scanned.
    bool already = true;
    CHECK(scanner.Add({"", 0x7F000001}, already) == 0 && !already && scanner.Add({"No-Such-Host.invalid", 0}, already) == 1 && !already);
    CHECK(scanner.Add({"no-such-host.INVALID", 0}, already) == 1 && already && scanner.Add({"", 0x7F000001}, already) == 0 && already);
    scanner.Start({{"", 0x7F000001}}, {open, closed}, {open}, scanner.Results());
    finish(scanner);
    std::vector<Found> kept = scanner.Results();
    CHECK(kept.size() == 2 && kept[0].byHand && kept[0].ports == std::vector<OpenPort>{{open}} && kept[1].byHand && kept[1].address == 0);
    scanner.Start({{"no-such-host.invalid", 0}}, {open}, {open}, kept);  // no computer after all: still listed, and said
    finish(scanner);
    CHECK(scanner.Results() == kept && scanner.TakeProblems().size() == 1);

    // Ports that aren't in the list are asked for a web page.
    struct Server {
        std::string reply;  // to the first thing said; empty says nothing
        int port = 0;
        std::atomic<int> asked{0};
        SOCKET socket = INVALID_SOCKET;
        std::thread thread;
    };
    Server servers[] = {{"HTTP/1.1 302 Found\r\nLocation: http://192.0.2.1/\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"},
                        {"SSH-2.0-test\r\n"}, {""}, {"HTTP/1.1 200 OK\r\nX: " + std::string(100000, 'x')},
                        {"HTTP/1.0 400 Bad Request\r\n\r\n"}, {"HTTP/1.1 200 OK\r\n\r\n"}};
    std::vector<int> theirs;
    for (Server& s : servers) {
        s.socket = listener(s.port);
        theirs.push_back(s.port);
        s.thread = std::thread([&s] {
            for (SOCKET c; (c = accept(s.socket, nullptr, nullptr)) != INVALID_SOCKET; closesocket(c)) {
                char got[4096];
                if (recv(c, got, sizeof(got), 0) <= 0) continue;  // only looked whether it is open
                ++s.asked;
                if (s.reply.empty()) recv(c, got, sizeof(got), 0);  // until the scan gives up
                else send(c, s.reply.data(), static_cast<int>(s.reply.size()), 0);
                shutdown(c, SD_SEND);
                while (recv(c, got, sizeof(got), 0) > 0) {}
            }
        });
    }
    std::sort(theirs.begin(), theirs.end());
    const ULONGLONG asking = GetTickCount64();
    scanner.Start({{"", 0x7F000001}}, theirs, {servers[5].port});
    finish(scanner);
    CHECK(GetTickCount64() - asking < 9000);
    const std::vector<Found> asked = scanner.Results();
    CHECK(asked.size() == 1 && asked[0].ports.size() == 6);
    const auto web = [&](int i) {
        for (const OpenPort& p : asked.at(0).ports)
            if (p.port == servers[i].port) return p.web;
        return Web::NotAsked;
    };
    CHECK(web(0) == Web::Http && servers[0].asked == 1);  // the redirect isn't followed
    CHECK(web(1) == Web::No && web(2) == Web::No && web(3) == Web::No);
    CHECK(web(4) == Web::Http);
    CHECK(servers[4].asked >= 2);  // asked with TLS too, as it said 400; some Windows versions try TLS again
    CHECK(web(5) == Web::NotAsked && servers[5].asked == 0);
    // Stopped while one is being asked: at once.
    scanner.Start({{"", 0x7F000001}}, {servers[2].port}, {});
    for (int i = 0; i < 100 && servers[2].asked < 3; ++i) Sleep(20);
    const ULONGLONG giving = GetTickCount64();
    scanner.Stop();
    CHECK(servers[2].asked == 3 && GetTickCount64() - giving < 1000);
    for (Server& s : servers) {
        closesocket(s.socket);
        s.thread.join();
    }

    // Stopped halfway, and started again while running.
    std::vector<int> all(65535);
    for (int i = 0; i < 65535; ++i) all[static_cast<size_t>(i)] = i + 1;
    const std::set<int> everyPort(all.begin(), all.end());  // this computer's own servers aren't asked anything
    scanner.Start({{"", 0x7F000001}}, all, everyPort);
    scanner.Start({{"", 0x7F000001}}, all, everyPort);
    Sleep(50);
    const ULONGLONG stopping = GetTickCount64();
    scanner.Stop();
    CHECK(!scanner.running() && scanner.done() < scanner.total() && GetTickCount64() - stopping < 5000);
    closesocket(a);
    WSACleanup();
}

static void TestMoreSettings() {
    const auto find = [](const std::vector<MoreSetting>& all, const std::string& key) {
        for (const MoreSetting& s : all)
            if (s.key == key) return s;
        return MoreSetting{};
    };
    // Every setting is on one page or another, and each default can be saved and is what an empty file gives.
    const std::vector<MoreSetting> fresh = MoreSettings(Json::MakeObject(), Settings{});
    const Json defaults = DefaultSettingsJson();
    for (size_t i = 0; i < defaults.objectSize(); ++i) CHECK(IsOnAnotherPage(defaults.keyAt(i)) != (find(fresh, defaults.keyAt(i)).key == defaults.keyAt(i)));
    Json written = Json::MakeObject();
    for (const MoreSetting& s : fresh) {
        Json value;
        std::string error;
        CHECK(!s.label.empty() && ParseMoreSetting(s, MoreSettingText(s), value, error));
        CHECK(value.Dump(-1) == s.usual.Dump(-1));
        written.set(s.key, value);
    }
    const Settings now = ParseSettings(written), none = ParseSettings(Json::MakeObject());
    CHECK(now.warnings.empty() && now.fontSize == none.fontSize && now.scrollback == none.scrollback && now.padding == none.padding);
    CHECK(now.opacity == none.opacity && now.theme == none.theme && now.editorCommand == none.editorCommand && now.copyOnSelect == none.copyOnSelect);

    Json root;
    CHECK(Json::Parse(R"({"defaultProfile":"Gone","cursorBlink":false,"networkMap":{"community":"hidden"},"theme":"light","keybindings":{}})", root));
    const std::vector<MoreSetting> all = MoreSettings(root, Settings{});
    CHECK(find(all, "keybindings").key.empty() && find(all, "networkMap").kind == MoreSetting::Kind::Any);  // an unknown one is there too
    const MoreSetting profile = find(all, "defaultProfile"), map = find(all, "networkMap");
    CHECK(std::count(profile.choices.begin(), profile.choices.end(), "Gone") == 1);  // kept, though there is no such profile
    CHECK(MoreSettingText(find(all, "cursorBlink")) == "Off" && MoreSettingText(find(all, "theme")) == "light");
    CHECK(MoreSettingSummary(map, MoreSettingText(map)) == "1 value");  // not what is in it
    CHECK(MoreSettingSummary(map, "{") == "(not valid JSON)");

    Json value;
    std::string error;
    const auto takes = [&](const char* key, const char* text) { return ParseMoreSetting(find(all, key), text, value, error); };
    CHECK(takes("fontSize", "13.5") && value.asNumber() == 13.5 && !takes("fontSize", "5") && !takes("fontSize", "73") && !takes("fontSize", "") && !takes("fontSize", "big"));
    CHECK(takes("scrollback", "0") && !takes("scrollback", "1.5") && !takes("scrollback", "-1") && !takes("scrollback", "\"5\""));
    CHECK(takes("cursorBlink", "On") && value.asBool() && takes("fontFace", "Consolas") && value.asString() == "Consolas");
    CHECK(takes("triggers", "[]") && !takes("triggers", "{}") && !takes("triggers", "") && !takes("triggers", "[") && !takes("defaults", "[]"));
    CHECK(takes("networkMap", "{}") && !takes("networkMap", "[]") && !takes("networkMap", "null"));
}

int main() {
#ifdef _WIN32
    // Not the user's error log.
    SetEnvironmentVariableW(L"TN_ERROR_LOG", (std::filesystem::temp_directory_path() / L"tn_core_tests_errors.log").c_str());
#endif
    TestErrorLog();
    TestMoreSettings();
    TestLongTextIsSearched();
    TestTriggerProblems();
    TestBarScroll();
    TestBasicPrint();
    TestSmartLinks();
    TestLineUtf8Cells();
    TestWrapAndScroll();
    TestCursorAndErase();
    TestSgr();
    TestAltScreen();
    TestPrivateSequences();
    TestSgrSubParameters();
    TestPacedWriter();
    TestOscAndMarks();
    TestCommandBlocks();
    TestSearchAll();
    TestPaneDiff();
    TestTheme();
    TestRedactedSessionText();
    TestSessionFileName();
    TestDsr();
    TestWideAndSearch();
    TestScrollRegion();
    TestResize();
    TestReflow();
    TestJson();
    TestParseColor();
    TestConfigInheritanceAndConflicts();
    TestHotkeySettings();
    TestSections();
    TestSectionOrderAndSettingsEdits();
    TestHiddenSections();
    TestStartAtLogin();
    TestShellIntegration();
    TestJumpList();
    TestUpdates();
    TestNamedWorkspaces();
    TestWtImport();
    TestShortcutSettings();
    TestWslTitles();
    TestSelectionsAcrossPanes();
    TestScrolledViewStays();
    TestTabNumbers();
    TestHosts();
    TestTrimPastedLine();
    TestSshKeys();
    TestAuditLog();
    TestCredentials();
    TestSecretVault();
    TestSessionLifetimes();
    TestTunnelLaunch();
    TestConnectionBook();
    TestHostLookup();
    TestHostRecords();
    TestSettingsRepositoryChecks();
    TestSettingsRepositorySecrets();
    TestSettingsRepositoryRestored();
#ifdef _WIN32
    TestSettingsRepositoryReplace();
    TestSettingsRepositoryGit();
#endif
    TestScannerInput();
    TestScannerServices();
    TestScannerScan();
    TestNetmapMap();
    TestNetmapArranging();
    TestNetmapSnmp();
    TestNetmapControllers();
    TestIconPacks();
    TestApplicationIcon();
    TestAccessibility();
    TestTunnels();
    TestPowerShellVersions();
    TestSftp();
    TestTftpProtocol();
    TestSerialPresets();
    TestTelnetHosts();
    TestAgents();
    TestContainers();
    TestCloudDiscovery();
    TestTimezones();
    TestProductionAndRemoteTimezones();
    TestCloudProfilesAndProduction();
    TestRcon();
    TestWebConsoles();
    TestPrSshSync();
    TestShellPaths();
    TestFallbackSearch();
    TestVaultParsing();
    TestFtpParsing();
    TestDosBox();
    TestAgentTerminalFeatures();
    TestSyncGate();
    TestKittyKeys();
    TestInlineImages();
    TestKittyGraphics();
    TestInspector();
    TestInspectorText();
    TestPython();
    TestHelpFiles();
    TestPluginApiReference();
    TestHelpButtons();
    TestAgentRequests();
    TestAgentPairing();
    TestAgentWrongCodes();
    TestAgentPermissions();
    TestAgentReading();
    TestAgentServing();
    TestAgentGuide();
#ifdef _WIN32
    TestAgentPipe();
    TestAgentPipeAbuse();
    TestAgentCommand();
    TestAgentWindows();
    TestComboFilter();
#if defined(_DEBUG) && !defined(__SANITIZE_ADDRESS__)
    // Again, now that what is kept for good is made: the debug heap must be whole, and nothing more allocated afterwards.
    const std::pair<const char*, void (*)()> again[] = {{"wrong codes", TestAgentWrongCodes}, {"pairing", TestAgentPairing}, {"serving", TestAgentServing},
                                                        {"pipe", TestAgentPipe}, {"pipe abuse", TestAgentPipeAbuse}, {"windows", TestAgentWindows}};
    for (const auto& [name, test] : again) {
        _CrtMemState before{}, after{}, diff{};
        _CrtMemCheckpoint(&before);
        test();
        _CrtMemCheckpoint(&after);
        const bool leaked = _CrtMemDifference(&diff, &before, &after) && static_cast<intptr_t>(diff.lCounts[_NORMAL_BLOCK]) > 0;
        if (leaked) std::printf("  %s: %zu blocks left\n", name, diff.lCounts[_NORMAL_BLOCK]);
        CHECK(!leaked && _CrtCheckMemory());
    }
#endif
#endif
    TestFileTransfer();
    TestFolds();
    TestRdp();
    TestVnc();
    TestInflateAndZrle();
    TestIsAiServer();
    TestAssistantCore();
    TestAssistantKeys();
    TestBannerLayout();
    TestHostClockLayout();
#ifdef _WIN32
    TestLocalModelServer();
    TestEverythingLive();
#endif
    TestTelnetCodec();
    TestWorkspaceSplitsAndNavigation();
    TestDetachAndMerge();
#ifdef _WIN32
    TestTelnetSession();
    TestConPtyNaturalExit();
    TestConPtyInteractiveExit();
    TestSecretInput();
    TestConPtyTerminate();
    TestEverythingReply();
    TestTftpServer();
    TestSftpLive();
#endif
    if (g_failures == 0) std::printf("All tests passed\n");
    return g_failures == 0 ? 0 : 1;
}
