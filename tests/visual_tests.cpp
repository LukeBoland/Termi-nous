// Visual tests: what a pane shows, checked without drawing it.
//
// The bugs these are for are ones where everything works but the user can't see it: an AI agent's input box (or a
// shell's prompt) below the bottom of its pane after the text size changes, or scrolled out of reach. They check:
//   - the grid: every row a pane's terminal is given is a row the renderer draws, for any pane and font size;
//   - the view: with the pane scrolled to the bottom, the line with the cursor, and the whole of an agent's input
//     box, are among the rows drawn, after zooming in and out, scrolling, output, folds and splits.
// The agent is a stand-in that draws its box the way Claude Code, Gemini CLI and Codex do: at the bottom, redrawn in
// place after each key and each resize.
//
// Build and run:  cmake --build out/build/windows-x64-release --target visual_tests && ctest -R visual_tests
#include <cstdlib>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "../src/PaneGrid.h"
#include "../src/Session.h"
#include "../src/Terminal.h"
#include "../src/Utf.h"
#include "../src/Workspace.h"

using namespace tn;

static int g_failures = 0;
static int g_checks = 0;

// Fails with what was being done, so that a sweep over many sizes says which one went wrong. Only the first few
// failures of each check are printed.
#define CHECK_AT(cond, where)                                                                    \
    do {                                                                                         \
        ++g_checks;                                                                              \
        if (!(cond)) {                                                                           \
            static int printed_ = 0;                                                             \
            if (printed_++ < 5)                                                                  \
                std::printf("FAILED %s:%d: %s\n    at %s\n", __FILE__, __LINE__, #cond,          \
                            std::string(where).c_str());                                         \
            ++g_failures;                                                                        \
        }                                                                                        \
    } while (0)
#define CHECK(cond) CHECK_AT(cond, "")

// ----------------------------------------------------------------------------------------------------------------
// Fonts and panes

// A cell's size for a font size, as the renderer measures it (Renderer::UpdateTextFormat): the width rounded to
// whole pixels, the height 1.1 times the line's, rounded up. The proportions are Cascadia Mono's, the default font.
static CellMetrics CellFor(double fontSize) {
    const double lineHeight = fontSize * 1.172;  // Cascadia Mono's ascent and descent
    return CellMetrics{std::max(4.0f, static_cast<float>(std::round(fontSize * 0.586))),
                std::max(8.0f, static_cast<float>(std::ceil(lineHeight * 1.1)))};
}

// Text sizes Ctrl + and Ctrl - go through (AppWindow: -6 to +24 on the settings' size, 12 by default).
static constexpr double kBaseFont = 12.0;
static constexpr int kZoomMin = -6, kZoomMax = 24;

static std::string Text(const Terminal& t, int64_t line) {
    std::string s;
    for (char32_t c : t.LineText(line)) AppendUtf8(s, c);
    return s;
}

static std::string Describe(const RectF& r) {
    char buf[128];
    std::snprintf(buf, sizeof(buf), "pane %.0fx%.0f at (%.0f,%.0f)", r.width(), r.height(), r.left, r.top);
    return buf;
}

// What AppWindow::ResizeAllPanesToLayout does for a pane (through FitPanesToLayout, as it does), with `cell` as the
// size of the font it will be drawn in. Returns the content rect, which the checks need for how many rows are drawn.
static RectF FitPane(PaneSession& pane, const RectF& bounds, float padding, const CellMetrics& cell) {
    Settings cfg;
    cfg.padding = padding;
    FitPanesToLayout({PaneLayout{&pane, bounds}}, cfg, 0.0, kGridHeaderHeight, [&](const PaneFont&) { return cell; });
    return GridContentRect(bounds, padding, kGridHeaderHeight, cell.width, cell.height);
}

// The rows of a pane the renderer draws, top to bottom, as Renderer::DrawPane picks them.
static std::vector<ViewRow> DrawnView(const PaneSession& pane, const RectF& content, float cellHeight) {
    std::vector<ViewRow> view = pane.ViewRows();
    view.resize(static_cast<size_t>(DrawnRows(content, cellHeight, static_cast<int>(view.size()))));
    return view;
}

// The row a line is drawn on, or -1 if it isn't drawn (off the pane, scrolled away or folded).
static int DrawnRowOf(const std::vector<ViewRow>& view, int64_t line) {
    for (size_t i = 0; i < view.size(); ++i)
        if (view[i].hidden == 0 && view[i].line == line) return static_cast<int>(i);
    return -1;
}

static int64_t CursorLine(const Terminal& t) { return t.screenTop() + t.cursorY(); }

// ----------------------------------------------------------------------------------------------------------------
// The grid

// Every row given to a pane's terminal is drawn, and every column fits, for any pane size, padding and text size.
// A row given but not drawn is the bottom one: where the prompt is.
static void TestGridFitsEveryPane() {
    for (int zoom = kZoomMin; zoom <= kZoomMax; ++zoom) {
        const CellMetrics cell = CellFor(kBaseFont + zoom);
        for (float padding : {0.0f, 4.0f, 8.0f, 16.0f}) {
            for (float h = 20.0f; h <= 1400.0f; h += 7.0f) {
                for (float w = 40.0f; w <= 2000.0f; w += 53.0f) {
                    const RectF bounds{10.0f, 30.0f, 10.0f + w, 30.0f + h};
                    const RectF content = GridContentRect(bounds, padding, kGridHeaderHeight, cell.width, cell.height);
                    const GridSize grid = GridForContent(content, cell.width, cell.height);
                    char where[160];
                    std::snprintf(where, sizeof(where), "%s, padding %.0f, font %.0f (cell %.0fx%.0f): %dx%d",
                                  Describe(bounds).c_str(), padding, kBaseFont + zoom, cell.width, cell.height,
                                  grid.cols, grid.rows);
                    CHECK_AT(grid.rows >= 1 && grid.cols >= 2, where);
                    CHECK_AT(DrawnRows(content, cell.height, grid.rows) == grid.rows, where);
                    // As many rows as fit: no empty band at the bottom a whole row high.
                    CHECK_AT(content.height() - grid.rows * cell.height < cell.height || grid.rows == 1, where);
                    if (content.width() >= 2.0f * cell.width)
                        CHECK_AT(grid.cols * cell.width <= content.width() + 0.01f, where);
                    // The grid is inside the pane, below its header.
                    CHECK_AT(content.top >= bounds.top + kGridHeaderHeight, where);
                    CHECK_AT(content.top + grid.rows * cell.height <= std::max(bounds.bottom, content.top + cell.height) + 1.0f,
                             where);
                }
            }
        }
    }
}

// The renderer's count: rows whose cells are inside the content, with a pixel's grace.
static void TestDrawnRows() {
    const RectF content{0.0f, 0.0f, 100.0f, 100.0f};
    CHECK(DrawnRows(content, 20.0f, 5) == 5);
    CHECK(DrawnRows(content, 20.0f, 6) == 5);   // the sixth would end at 120
    CHECK(DrawnRows(content, 20.2f, 5) == 5);   // ends at 101: within the grace
    CHECK(DrawnRows(content, 20.5f, 5) == 4);   // ends at 102.5: cut off, so not drawn
    CHECK(DrawnRows(content, 200.0f, 1) == 0);  // taller than the pane
    CHECK(DrawnRows(content, 20.0f, 0) == 0);
}

// The cursor an AI agent draws itself (one character in inverse video, the real cursor hidden), found so that it can
// be drawn as an empty box where typing doesn't go; highlighted words and rows aren't taken for it.
static void TestFindDrawnCursor() {
    int64_t line = -1;
    int col = -1;
    auto screen = [](const std::string& text) {
        auto t = std::make_unique<Terminal>(40, 6);
        t->Feed(text);
        return t;
    };
    // Claude Code's input box: "> hello" with the caret on the "l" after it, the real cursor hidden.
    auto agent = screen("\x1b[?25l\r\n> hel\x1b[7ml\x1b[27mo");
    CHECK(FindDrawnCursor(*agent, line, col) && line == agent->screenTop() + 1 && col == 5);
    // At the end of what is typed: an inverse space.
    auto atEnd = screen("\x1b[?25l> hi\x1b[7m \x1b[27m");
    CHECK(FindDrawnCursor(*atEnd, line, col) && col == 4);
    // The real cursor shown: nothing to find (it is drawn as it is).
    auto shown = screen("> hel\x1b[7ml\x1b[27mo");
    CHECK(!FindDrawnCursor(*shown, line, col));
    // A highlighted word or row is a run, not a cursor; the single cell beside it still is.
    auto menu = screen("\x1b[?25l\x1b[7m Yes, proceed \x1b[27m\r\n No\r\n> a\x1b[7mb\x1b[27m");
    CHECK(FindDrawnCursor(*menu, line, col) && line == menu->screenTop() + 2 && col == 3);
    // Two single cells: which is the cursor can't be told, so neither is taken.
    auto two = screen("\x1b[?25l\x1b[7ma\x1b[27m b \x1b[7mc\x1b[27m");
    CHECK(!FindDrawnCursor(*two, line, col));
    // None at all.
    auto none = screen("\x1b[?25lplain text");
    CHECK(!FindDrawnCursor(*none, line, col));
    // A wide character in inverse video is one cell, its spacer no neighbour.
    auto wide = screen("\x1b[?25l> \x1b[7m\xE4\xB8\xAD\x1b[27mx");
    CHECK(FindDrawnCursor(*wide, line, col) && col == 2);
}

// Where the empty box goes for a program's own cursor: also where its cursor was, once the program takes it away on
// losing the keyboard (Gemini CLI, told through focus reports).
static void TestPlaceDrawnCursor() {
    int64_t line = -1;
    int col = -1;
    Terminal t(40, 6);
    DrawnCursorMemory memory;
    // Gemini's input box as it draws it while it has the keyboard: focus reports asked for, its caret an inverse
    // space, and the real cursor shown on it. Remembered; nothing drawn (the real cursor is).
    t.Feed("\x1b[?1004h\r\n> \x1b[7m \x1b[27m Type your message\x1b[2;3H");
    CHECK(!PlaceDrawnCursor(t, true, memory, line, col));
    CHECK(memory.line == t.screenTop() + 1 && memory.col == 2 && !memory.altScreen);
    // Elsewhere, before it is told: the real cursor is still shown, drawn as it is (an empty box), and the place kept.
    CHECK(!PlaceDrawnCursor(t, false, memory, line, col) && memory.col == 2);
    // Told of the focus going, it hides the cursor and draws the line again without its caret: the box where it was.
    t.Feed("\x1b[?25l\r\x1b[2K>   Type your message");
    line = -1;
    col = -1;
    CHECK(PlaceDrawnCursor(t, false, memory, line, col) && line == t.screenTop() + 1 && col == 2);
    // Never remembered (the program started while typing went elsewhere): nothing.
    DrawnCursorMemory none;
    CHECK(!PlaceDrawnCursor(t, false, none, line, col));
    // The caret drawn with the real cursor hidden (Claude Code's way): remembered and placed there.
    t.Feed("\r\x1b[2K> ab\x1b[7m \x1b[27m");
    CHECK(!PlaceDrawnCursor(t, true, memory, line, col) && memory.col == 4);
    CHECK(PlaceDrawnCursor(t, false, memory, line, col) && col == 4);
    // A program not told of the focus: a cursor it hides (while busy, say) gets no box where it was.
    t.Feed("\x1b[?1004l");
    t.Feed("\r\x1b[2Kbusy");
    CHECK(!PlaceDrawnCursor(t, false, memory, line, col));
    // The program ended (focus reports off, the cursor shown) and the next one hides the cursor: no box where the old
    // one's was.
    t.Feed("\x1b[?25h");
    CHECK(!PlaceDrawnCursor(t, false, memory, line, col));
    t.Feed("\x1b[?25l");
    CHECK(!PlaceDrawnCursor(t, false, memory, line, col));
    t.Feed("\x1b[?1004h");
    // Remembered on the alternate screen, not drawn on the main one after the program leaves it.
    t.Feed("\x1b[?1049h\x1b[?25l> \x1b[7m \x1b[27m");
    CHECK(!PlaceDrawnCursor(t, true, memory, line, col) && memory.altScreen);
    t.Feed("\x1b[?1049l\x1b[?25l");
    CHECK(!PlaceDrawnCursor(t, false, memory, line, col));
    // Nor once the remembered line has scrolled off the screen.
    Terminal s(40, 3);
    DrawnCursorMemory gone;
    s.Feed("\x1b[?1004h\x1b[?25l> \x1b[7m \x1b[27m");
    CHECK(!PlaceDrawnCursor(s, true, gone, line, col) && gone.line == s.screenTop());
    s.Feed("\r\x1b[2K\r\n1\r\n2\r\n3\r\n4");
    CHECK(!PlaceDrawnCursor(s, false, gone, line, col));
    // Never typed into (another pane's program that hides the cursor): nothing.
    Terminal quiet(40, 3);
    DrawnCursorMemory never;
    quiet.Feed("\x1b[?1004h\x1b[?25lworking...");
    CHECK(!PlaceDrawnCursor(quiet, false, never, line, col));
}

// ----------------------------------------------------------------------------------------------------------------
// Splits

// A pane tree, each leaf a pane with a screenful of output and a prompt at the bottom.
struct Split {
    std::unique_ptr<SplitNode> root;
    std::vector<std::shared_ptr<PaneSession>> panes;

    std::unique_ptr<SplitNode> Leaf() {
        Profile p;
        p.name = "test";
        auto pane = std::make_shared<PaneSession>(panes.size() + 1, p, 80, 24, 1000, std::vector<Trigger>{}, "");
        for (int i = 0; i < 60; ++i) pane->terminal().Feed("output line " + std::to_string(i) + "\r\n");
        pane->terminal().Feed("PS C:\\> ");
        panes.push_back(pane);
        auto node = std::make_unique<SplitNode>();
        node->pane = pane;
        return node;
    }
    static std::unique_ptr<SplitNode> Node(SplitAxis axis, float ratio, std::unique_ptr<SplitNode> a, std::unique_ptr<SplitNode> b) {
        auto node = std::make_unique<SplitNode>();
        node->axis = axis;
        node->ratio = ratio;
        node->first = std::move(a);
        node->second = std::move(b);
        return node;
    }
};

// Panes split down to their smallest (a ratio of 0.1), at every text size: the prompt in each is drawn. A small pane
// with a big font has room for one row or less, and the prompt must still be the row shown.
static void TestSplitPanesKeepThePrompt() {
    Split s;
    // Left: three stacked, the top one tiny. Right: two side by side under a tall one, split at 0.9.
    auto left = Split::Node(SplitAxis::Vertical, 0.1f, s.Leaf(), Split::Node(SplitAxis::Vertical, 0.5f, s.Leaf(), s.Leaf()));
    auto right = Split::Node(SplitAxis::Vertical, 0.9f, s.Leaf(), Split::Node(SplitAxis::Horizontal, 0.1f, s.Leaf(), s.Leaf()));
    s.root = Split::Node(SplitAxis::Horizontal, 0.5f, std::move(left), std::move(right));

    for (const RectF area : {RectF{0, 0, 1280, 720}, RectF{0, 0, 640, 360}, RectF{0, 0, 2560, 1400}}) {
        for (int step = 0; step <= 2 * (kZoomMax - kZoomMin); ++step) {
            // Up to the largest text, then back down.
            const int zoom = step <= kZoomMax - kZoomMin ? kZoomMin + step : kZoomMax - (step - (kZoomMax - kZoomMin));
            const CellMetrics cell = CellFor(kBaseFont + zoom);
            std::vector<PaneLayout> layouts;
            std::vector<DividerHit> dividers;
            ComputePaneLayout(s.root.get(), nullptr, area, kGridPaneGap, layouts, dividers);
            CHECK(layouts.size() == s.panes.size());
            for (const PaneLayout& pl : layouts) {
                const RectF content = FitPane(*pl.pane, pl.bounds, 4.0f, cell);
                const Terminal& t = pl.pane->terminal();
                const auto view = DrawnView(*pl.pane, content, cell.height);
                const std::string where = Describe(pl.bounds) + ", font " + std::to_string(kBaseFont + zoom) + ", rows " +
                                          std::to_string(t.rows()) + ", drawn " + std::to_string(view.size());
                CHECK_AT(static_cast<int>(view.size()) == t.rows(), where);
                const int row = DrawnRowOf(view, CursorLine(t));
                CHECK_AT(row >= 0, where);
                // The prompt: in a narrow pane wrapped onto rows above the cursor's (lines are reflowed), or, where the
                // width left too little of it, as much as there is.
                std::string prompt;
                if (row >= 0) {
                    int64_t first = view[static_cast<size_t>(row)].line;
                    while (first > t.firstLine() && t.GetLine(first - 1).wrapped) --first;
                    for (int64_t l = first; l <= view[static_cast<size_t>(row)].line; ++l) {
                        std::string part;
                        for (const Cell& c : t.GetLine(l).cells)
                            if (c.ch != 0) AppendUtf8(part, c.ch);
                        prompt += part;
                    }
                    while (!prompt.empty() && prompt.back() == ' ') prompt.pop_back();
                }
                CHECK_AT(!prompt.empty() && std::string("PS C:\\>").rfind(prompt, 0) == 0, where + ": " + prompt);
            }
        }
    }
}

// Panes are measured in the font each will be drawn in, at the zoom now: a profile's own font for its panes, the
// settings' for the rest. Measured in whichever font was drawn last instead (as before 772cf07), a bigger font got
// more rows than it has room for, and the prompt was below the bottom of the pane.
static void TestPanesMeasuredInTheirOwnFont() {
    Settings cfg;
    cfg.fontFace = "Cascadia Mono";
    cfg.fontSize = 12.0;
    cfg.padding = 6.0;
    Profile plain;
    plain.name = "plain";
    Profile big;
    big.name = "big";
    big.fontFace = "Consolas";
    big.fontSize = 20.0;
    CHECK(FontForPane(cfg, plain, 0.0).face == "Cascadia Mono" && FontForPane(cfg, plain, 0.0).size == 12.0f);
    CHECK(FontForPane(cfg, plain, -3.0).size == 9.0f);
    CHECK(FontForPane(cfg, big, 4.0).face == "Consolas" && FontForPane(cfg, big, 4.0).size == 24.0f);

    std::vector<std::shared_ptr<PaneSession>> panes;
    for (const Profile* p : {&plain, &big, &plain}) {
        panes.push_back(std::make_shared<PaneSession>(panes.size() + 1, *p, 80, 24, 1000, std::vector<Trigger>{}, ""));
        for (int i = 0; i < 60; ++i) panes.back()->terminal().Feed("output line " + std::to_string(i) + "\r\n");
        panes.back()->terminal().Feed("$ ");
    }
    const std::vector<PaneLayout> layouts = {PaneLayout{panes[0].get(), RectF{0, 0, 600, 700}},
                                             PaneLayout{panes[1].get(), RectF{604, 0, 1200, 348}},
                                             PaneLayout{panes[2].get(), RectF{604, 352, 1200, 700}}};
    auto zoomTo = [&](int zoom) {
        std::vector<PaneFont> asked;
        FitPanesToLayout(layouts, cfg, zoom, kGridHeaderHeight, [&](const PaneFont& f) {
            asked.push_back(f);
            return CellFor(f.size);
        });
        CHECK(asked.size() == layouts.size());
        for (size_t i = 0; i < layouts.size() && i < asked.size(); ++i) {
            PaneSession& pane = *layouts[i].pane;
            const PaneFont font = FontForPane(cfg, pane.profile(), zoom);
            const std::string where = pane.profile().name + " pane, zoom " + std::to_string(zoom);
            CHECK_AT(asked[i].face == font.face && asked[i].size == font.size, where + ": measured in another font");
            const CellMetrics cell = CellFor(font.size);
            const RectF content = GridContentRect(layouts[i].bounds, 6.0f, kGridHeaderHeight, cell.width, cell.height);
            const auto view = DrawnView(pane, content, cell.height);
            CHECK_AT(static_cast<int>(view.size()) == pane.terminal().rows(), where + ": rows given but not drawn");
            CHECK_AT(DrawnRowOf(view, CursorLine(pane.terminal())) >= 0, where + ": the prompt isn't drawn");
        }
    };
    for (int z = 0; z <= kZoomMax; ++z) zoomTo(z);
    for (int z = kZoomMax; z >= kZoomMin; --z) zoomTo(z);
}

// ----------------------------------------------------------------------------------------------------------------
// An AI agent

// A stand-in for an AI agent's command line, as a session: a conversation that scrolls up, and at the bottom an input
// box redrawn in place, with the cursor in it. Like the real ones it draws only on what it is sent and on resizes,
// and redraws the box at the new width when resized. `altScreen` draws it full screen instead, the box on the bottom
// rows (as a full-screen program would).
class FakeAgent : public ISession {
public:
    FakeAgent(std::function<void(const char*, size_t)> onData, bool altScreen) : onData_(std::move(onData)), alt_(altScreen) {}

    bool Start(int cols, int rows, std::string*) override {
        cols_ = cols;
        rows_ = rows;
        std::string out = alt_ ? "\x1b[?1049h" : "";
        out += "Welcome to the stand-in agent\r\n";
        Emit(out);
        DrawFrame(true);
        return true;
    }
    void Write(const std::string& data) override {
        for (char c : data) {
            if (c == '\r') {
                Answer(input_, 30);
                input_.clear();
            } else if (c == 0x7F) {
                if (!input_.empty()) input_.pop_back();
            } else if (static_cast<unsigned char>(c) >= 0x20) {
                input_ += c;
            }
        }
        DrawFrame(false);
    }
    void Resize(int cols, int rows) override {
        cols_ = cols;
        rows_ = rows;
        DrawFrame(false);
    }
    void Terminate() override { alive_ = false; }
    bool IsAlive() const override { return alive_; }

    // Output that comes without being asked for (a long answer streaming in), with the box redrawn under it.
    void Answer(const std::string& prompt, int lines) {
        std::string out = EraseFrame();
        if (!alt_) {
            out += "> " + prompt + "\r\n";
            for (int i = 0; i < lines; ++i) out += "  answer line " + std::to_string(++answered_) + "\r\n";
        }
        Emit(out);
        frameDrawn_ = false;
        DrawFrame(false);
    }

    const std::string& input() const { return input_; }
    // The line typed on as last drawn (without its right border), and the column the cursor was left in.
    const std::string& inputRow() const { return inputRow_; }
    int cursorCol() const { return cursorCol_; }

private:
    // The box: its top border, the line typed on, its bottom border and a line of hints, as many of them as there
    // are rows for (a real agent's box would just be cut off, but that is the agent's doing, not the terminal's).
    // The cursor goes on the line typed on, after what has been typed. Each line is cut to the width, so none wraps.
    std::vector<std::string> FrameLines(int& inputLine) {
        const int width = std::max(2, cols_);
        auto border = [&](const char* left, const char* right) {
            std::string s = left;
            for (int i = 0; i < width - 2; ++i) s += "\xE2\x94\x80";  // ─
            return s + right;
        };
        // The typed text's tail, as much as fits between "│ > " and the right border.
        const int room = std::max(0, width - 5);
        const std::string shown = input_.size() > static_cast<size_t>(room) ? input_.substr(input_.size() - room) : input_;
        std::string row = "\xE2\x94\x82";  // │
        int rowCols = 1;
        for (char c : std::string(" > ") + shown) {
            if (rowCols >= width - 1) break;
            row += c;
            ++rowCols;
        }
        inputRow_ = row;
        cursorCol_ = std::min(rowCols, width - 1);
        const std::string typed = row + std::string(static_cast<size_t>(width - 1 - rowCols), ' ') + "\xE2\x94\x82";
        std::vector<std::string> lines;
        inputLine = 0;
        if (rows_ >= 2) {
            lines.push_back(border("\xE2\x95\xAD", "\xE2\x95\xAE"));  // ╭ ╮
            inputLine = 1;
        }
        lines.push_back(typed);
        if (rows_ >= 3) lines.push_back(border("\xE2\x95\xB0", "\xE2\x95\xAF"));  // ╰ ╯
        if (rows_ >= 4) lines.push_back(std::string("  ? for shortcuts").substr(0, static_cast<size_t>(width)));
        return lines;
    }
    static std::string Move(int n, char direction) {  // n cells; none for 0 (CSI 0 A would move one)
        return n > 0 ? "\x1b[" + std::to_string(n) + direction : "";
    }
    std::string EraseFrame() {
        if (!frameDrawn_ || alt_) return "";
        frameDrawn_ = false;
        return Move(drawnInputLine_, 'A') + "\r\x1b[J";  // to the box's top, and erase from there down
    }
    void DrawFrame(bool first) {
        std::string out = first ? "" : EraseFrame();
        int inputLine = 0;
        const std::vector<std::string> lines = FrameLines(inputLine);
        const int count = static_cast<int>(lines.size());
        if (alt_) {
            out += "\x1b[2J";
            const int top = std::max(1, rows_ - count + 1);
            for (int i = 0; i < count; ++i) out += "\x1b[" + std::to_string(top + i) + ";1H" + lines[static_cast<size_t>(i)];
            out += "\x1b[" + std::to_string(top + inputLine) + ";" + std::to_string(cursorCol_ + 1) + "H";
        } else {
            for (int i = 0; i < count; ++i) out += (i ? "\r\n" : "") + lines[static_cast<size_t>(i)];
            out += Move(count - 1 - inputLine, 'A') + "\r" + Move(cursorCol_, 'C');
        }
        drawnInputLine_ = inputLine;
        frameDrawn_ = true;
        Emit(out);
    }
    void Emit(const std::string& s) {
        if (onData_) onData_(s.data(), s.size());
    }

    std::function<void(const char*, size_t)> onData_;
    bool alt_;
    bool alive_ = true;
    bool frameDrawn_ = false;
    int drawnInputLine_ = 0;  // the box's line the cursor was left on, last drawn
    std::string inputRow_;
    int cursorCol_ = 0;
    int cols_ = 80, rows_ = 24;
    int answered_ = 0;
    std::string input_;
};

#ifdef _WIN32
// A pane running the stand-in agent, through the plugin session hook, as the AI Agents plugin's sessions are.
struct AgentPane {
    FakeAgent* agent = nullptr;
    std::unique_ptr<PaneSession> pane;
    RectF bounds{0, 0, 900, 600};
    RectF content;
    CellMetrics cell = CellFor(kBaseFont);

    explicit AgentPane(bool altScreen = false, const std::string& before = "") {
        SetPluginSessionFactory([this, altScreen](const Profile&, std::function<void(const char*, size_t)> onData,
                                                  std::function<void(int)>) -> std::unique_ptr<ISession> {
            auto a = std::make_unique<FakeAgent>(std::move(onData), altScreen);
            agent = a.get();
            return a;
        });
        Profile p;
        p.name = "Agent";
        p.type = ProfileType::Plugin;
        p.plugin = "agents";
        pane = std::make_unique<PaneSession>(1, p, 80, 24, 2000, std::vector<Trigger>{}, "");
        if (!before.empty()) pane->terminal().Feed(before);  // what the shell showed before the agent started
        content = FitPane(*pane, bounds, 4.0f, cell);
        CHECK(pane->Start(nullptr));
        pane->DrainOutput(true);
        SetPluginSessionFactory(nullptr);
    }
    void Zoom(int zoom) {
        cell = CellFor(kBaseFont + zoom);
        content = FitPane(*pane, bounds, 4.0f, cell);
        pane->DrainOutput(true);
    }
    void MoveTo(const RectF& r) {
        bounds = r;
        content = FitPane(*pane, bounds, 4.0f, cell);
        pane->DrainOutput(true);
    }
    void Type(const std::string& s) {
        pane->SendInput(s);
        pane->DrainOutput(true);
    }
    std::vector<ViewRow> View() const { return DrawnView(*pane, content, cell.height); }
};

// The agent's input box is wholly in view, with the cursor on its typing line after what has been typed.
static void CheckBoxShown(const AgentPane& a, const std::string& where) {
    const Terminal& t = a.pane->terminal();
    const auto view = a.View();
    const std::string at = where + " (" + Describe(a.bounds) + ", cell " + std::to_string(static_cast<int>(a.cell.width)) +
                           "x" + std::to_string(static_cast<int>(a.cell.height)) + ", " + std::to_string(t.cols()) + "x" +
                           std::to_string(t.rows()) + ", " + std::to_string(view.size()) + " rows drawn, scrolled " +
                           std::to_string(a.pane->scrollOffset()) + ")";
    CHECK_AT(a.pane->scrollOffset() == 0, at);
    const int cursorRow = DrawnRowOf(view, CursorLine(t));
    CHECK_AT(cursorRow >= 0, at + ": the cursor isn't on a row drawn");
    if (cursorRow < 0) return;
    const std::string typing = Text(t, view[static_cast<size_t>(cursorRow)].line);
    CHECK_AT(typing.rfind(a.agent->inputRow(), 0) == 0,
             at + ": the cursor's row is \"" + typing + "\", not \"" + a.agent->inputRow() + "\"");
    CHECK_AT(t.cursorX() == a.agent->cursorCol(), at + ": the cursor isn't after what was typed");
    // Its borders, above and below, when there are rows for them.
    if (t.rows() >= 2) {
        const bool rowAbove = cursorRow >= 1;
        CHECK_AT(rowAbove, at + ": the box's top border isn't drawn");
        if (rowAbove) CHECK_AT(Text(t, view[static_cast<size_t>(cursorRow - 1)].line).rfind("\xE2\x95\xAD", 0) == 0, at);  // ╭
    }
    if (t.rows() >= 3) {
        const bool rowBelow = cursorRow + 1 < static_cast<int>(view.size());
        CHECK_AT(rowBelow, at + ": the box's bottom border isn't drawn");
        if (rowBelow) CHECK_AT(Text(t, view[static_cast<size_t>(cursorRow + 1)].line).rfind("\xE2\x95\xB0", 0) == 0, at);  // ╰
    }
}

// Ctrl + up to the largest text and Ctrl - down to the smallest, one step at a time: the box stays in view.
static void ZoomThroughEverySize(AgentPane& a, const std::string& what) {
    for (int z = 0; z <= kZoomMax; ++z) {
        a.Zoom(z);
        CheckBoxShown(a, what + ", zoomed in to +" + std::to_string(z));
    }
    for (int z = kZoomMax; z >= kZoomMin; --z) {
        a.Zoom(z);
        CheckBoxShown(a, what + ", zoomed out to " + std::to_string(z));
    }
    a.Zoom(0);
    CheckBoxShown(a, what + ", text size reset");
}

static void TestAgentBoxThroughTextSizes() {
    {
        AgentPane a;
        CheckBoxShown(a, "agent started");
        a.Type("hello");
        CheckBoxShown(a, "typed");
        ZoomThroughEverySize(a, "a new conversation");
    }
    {  // With pages of conversation above it, and something half typed.
        AgentPane a;
        for (int i = 0; i < 40; ++i) a.Type("question " + std::to_string(i) + "\r");
        a.Type("half typ");
        ZoomThroughEverySize(a, "a long conversation");
        // Several steps at once, as Ctrl and a fast wheel do.
        for (int z : {0, 12, 2, 24, -6, 18, 0}) {
            a.Zoom(z);
            CheckBoxShown(a, "jumped to " + std::to_string(z));
        }
    }
    {  // Full screen, as a program on the alternate screen draws it.
        AgentPane a(true);
        a.Type("full screen");
        ZoomThroughEverySize(a, "on the alternate screen");
    }
}

// Scrolled up to read the conversation, then the text size changed: back at the bottom the box is there, and
// typing brings it back. The view doesn't jump somewhere unrelated meanwhile.
static void TestAgentBoxAfterScrolling() {
    AgentPane a;
    for (int i = 0; i < 30; ++i) a.Type("question " + std::to_string(i) + "\r");
    for (int z : {4, 10, -3, 0}) {
        a.pane->ScrollBy(25);
        CHECK(a.pane->scrollOffset() == 25);
        const auto before = a.View();
        a.Zoom(z);
        const auto after = a.View();
        const std::string where = "scrolled up then zoomed to " + std::to_string(z);
        CHECK_AT(a.pane->scrollOffset() > 0, where + ": jumped to the bottom");
        bool overlap = false;  // some line read before is still in view
        for (const ViewRow& r : before) overlap = overlap || DrawnRowOf(after, r.line) >= 0;
        CHECK_AT(overlap, where + ": the view moved away from what was being read");
        a.pane->ScrollToBottom();
        CheckBoxShown(a, where + ", then back to the bottom");
        a.pane->ScrollBy(25);
        a.Type("x");  // typing goes to the bottom
        CheckBoxShown(a, where + ", then typed");
        a.Type("\x7F");
    }
    // Wheeling up past the top and down past the bottom.
    a.pane->ScrollBy(100000);
    a.pane->ScrollBy(-100001);
    CheckBoxShown(a, "scrolled to the top and back past the bottom");
    // Scrolled up while an answer streams in.
    a.pane->ScrollBy(10);
    a.agent->Answer("streamed", 200);
    a.pane->DrainOutput(true);
    a.pane->ScrollToBottom();
    CheckBoxShown(a, "an answer streamed in while scrolled up");
    // At the bottom while it streams: it stays at the bottom.
    a.agent->Answer("streamed", 200);
    a.pane->DrainOutput(true);
    CheckBoxShown(a, "an answer streamed in at the bottom");
}

// The pane changes size under the agent: the window resized, a split made and closed, a pane zoomed.
static void TestAgentBoxThroughPaneSizes() {
    AgentPane a;
    for (int i = 0; i < 10; ++i) a.Type("question " + std::to_string(i) + "\r");
    a.Type("typing");
    for (const RectF r : {RectF{0, 0, 900, 300}, RectF{0, 0, 900, 120}, RectF{0, 0, 900, 70}, RectF{0, 0, 300, 600},
                          RectF{0, 0, 120, 600}, RectF{450, 300, 900, 600}, RectF{0, 0, 2560, 1400}, RectF{0, 0, 900, 600}}) {
        a.MoveTo(r);
        CheckBoxShown(a, "pane resized");
        for (int z : {6, 24, -6}) {
            a.Zoom(z);
            CheckBoxShown(a, "pane resized and zoomed to " + std::to_string(z));
        }
        a.Zoom(0);
    }
}

// Folded command output above the agent (from the shell it was started in) changes how many rows the view has, and
// the scroll arithmetic must allow for it.
static void TestAgentBoxWithFolds() {
    std::string before;
    for (int c = 0; c < 6; ++c) {
        before += "\x1b]133;A\x07PS C:\\> \x1b]133;B\x07dir\r\n\x1b]133;C\x07";
        for (int i = 0; i < 20; ++i) before += "file " + std::to_string(c) + "." + std::to_string(i) + "\r\n";
        before += "\x1b]133;D;0\x07";
    }
    before += "\x1b]133;A\x07PS C:\\> \x1b]133;B\x07agent\r\n\x1b]133;C\x07";
    AgentPane a(false, before);
    a.Type("question\r");
    CHECK(a.pane->FoldAll(true));
    CheckBoxShown(a, "the shell's output folded");
    ZoomThroughEverySize(a, "with folds");
    a.pane->ScrollBy(5);
    a.Zoom(10);
    a.pane->ScrollToBottom();
    CheckBoxShown(a, "with folds, scrolled, zoomed");
    CHECK(a.pane->FoldAll(false));
    CheckBoxShown(a, "unfolded");
    CHECK(a.pane->FoldAll(true));
    a.Zoom(0);
    CheckBoxShown(a, "folded again, zoom reset");
}

// A real program in Windows' pseudoconsole, which repaints the screen itself after a resize, in a 900 by 600 pane.
struct ConPtyPane {
    PaneSession pane;
    RectF bounds{0, 0, 900, 600};
    CellMetrics cell = CellFor(kBaseFont);
    RectF content;
    bool failed = false;

    explicit ConPtyPane(const std::string& commandLine) : pane(1, Prof(commandLine), 80, 24, 2000, std::vector<Trigger>{}, "") {
        content = FitPane(pane, bounds, 4.0f, cell);
        CHECK(pane.Start(nullptr));
    }
    ~ConPtyPane() { pane.Terminate(); }
    static Profile Prof(const std::string& commandLine) {
        Profile p;
        p.name = "Test";
        p.commandLine = commandLine;
        return p;
    }
    // What is drawn must be right, as `problem` says by returning nothing, once the output has been quiet for a while (the
    // pseudoconsole repaints a little after a resize). A busy computer takes its time, and pauses in the middle, so what
    // isn't right yet is waited for, but not long again once something stayed wrong.
    void Check(const std::string& where, const std::function<std::string()>& problem, int quietMs = 300, int seconds = 30) {
        auto quietSince = std::chrono::steady_clock::now();
        const auto deadline = quietSince + std::chrono::seconds(failed ? 2 : seconds);
        while (std::chrono::steady_clock::now() < deadline) {
            if (pane.DrainOutput(true)) quietSince = std::chrono::steady_clock::now();
            else if (std::chrono::steady_clock::now() - quietSince > std::chrono::milliseconds(quietMs) && problem().empty()) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        const std::string wrong = problem();
        failed = failed || !wrong.empty();
        CHECK_AT(wrong.empty(), At(where) + ": " + wrong);
    }
    void Zoom(int z) {
        cell = CellFor(kBaseFont + z);
        content = FitPane(pane, bounds, 4.0f, cell);
    }
    std::vector<ViewRow> View() const { return DrawnView(pane, content, cell.height); }
    std::string At(const std::string& where) const {
        const Terminal& t = pane.terminal();
        return where + " (" + std::to_string(t.cols()) + "x" + std::to_string(t.rows()) + ", cell " +
               std::to_string(static_cast<int>(cell.height)) + " high)";
    }
    // The row the cursor is drawn on. Otherwise -1, and what is wrong: this much must be right in every view.
    int CursorRow(std::string& wrong) const {
        const auto view = View();
        const int row = DrawnRowOf(view, CursorLine(pane.terminal()));
        if (pane.scrollOffset() != 0) wrong = "it is scrolled back";
        else if (static_cast<int>(view.size()) != pane.terminal().rows()) wrong = "rows given but not drawn";
        else if (row < 0) wrong = "the cursor isn't on a row drawn";
        return wrong.empty() ? row : -1;
    }
};

static constexpr int kConPtyZooms[] = {2, 4, 8, 12, 16, 20, 24, 10, 0, -3, -6, 0};

// Command Prompt: its prompt, with what is being typed at it, stays drawn through the text sizes.
static void TestConPtyPromptThroughTextSizes() {
    ConPtyPane c("cmd.exe /d /k prompt TNPROMPT$G");
    auto check = [&](const std::string& where, const std::string& typed, const std::string& above = "") {
        c.Check(where, [&] {
            std::string wrong;
            const int row = c.CursorRow(wrong);
            if (row < 0) return wrong;
            const Terminal& t = c.pane.terminal();
            const auto view = c.View();
            const std::string line = Text(t, view[static_cast<size_t>(row)].line);
            if (line != "TNPROMPT>" + typed) return "the cursor's row is \"" + line + "\"";
            if (t.cursorX() != 9 + static_cast<int>(typed.size())) return "the cursor is in column " + std::to_string(t.cursorX());
            if (!above.empty() && std::none_of(view.begin(), view.end(), [&](const ViewRow& r) { return Text(t, r.line) == above; }))
                return "\"" + above + "\" isn't there";
            return std::string();
        });
    };
    check("Command Prompt started", "");
    c.pane.SendInput("for /l %i in (1,1,150) do @echo line %i\r");
    check("after a screen and a half of output", "", "line 150");
    for (int z : kConPtyZooms) {
        c.Zoom(z);
        check("Command Prompt, zoomed to " + std::to_string(z), "");
    }
    c.pane.SendInput("echo typed");
    check("Command Prompt, half-typed", "echo typed");
    for (int z : {6, 24, 0}) {
        c.Zoom(z);
        check("Command Prompt, half-typed, zoomed to " + std::to_string(z), "echo typed");
    }
}

// The live test's stand-in agent (fake_agent.ps1) in PowerShell: its box, the line typed on in magenta between cyan
// borders, is drawn through the text sizes. This checks the stand-in as well, as the live test relies on it.
static void TestConPtyAgentThroughTextSizes() {
    ConPtyPane c("powershell.exe -NoLogo -NoProfile -ExecutionPolicy Bypass -File \"" TN_SOURCE_DIR "/tests/fake_agent.ps1\"");
    const Color magenta = RgbColor(255, 0, 255), cyan = RgbColor(0, 255, 255);
    auto background = [&](int64_t line) { return c.pane.terminal().GetLine(line).cells.at(0).bg; };
    auto check = [&](const std::string& where, const std::string& typed, int quietMs = 300, int seconds = 30) {
        c.Check(where, [&] {
            std::string wrong;
            const int row = c.CursorRow(wrong);
            if (row < 0) return wrong;
            const Terminal& t = c.pane.terminal();
            const auto view = c.View();
            const int64_t line = view[static_cast<size_t>(row)].line;
            if (background(line) != magenta) return std::string("the cursor isn't on the box's line");
            std::string want = " > " + typed;  // as the line's text is read: without the spaces at its end
            while (!want.empty() && want.back() == ' ') want.pop_back();
            if (Text(t, line) != want) return "the box's line is \"" + Text(t, line) + "\"";
            if (t.cursorX() == 0) return std::string("the cursor is at the start of the box's line");
            if (t.rows() >= 2 && (row < 1 || background(view[static_cast<size_t>(row - 1)].line) != cyan)) return std::string("no top border");
            if (t.rows() >= 3 && (row + 1 >= static_cast<int>(view.size()) || background(view[static_cast<size_t>(row + 1)].line) != cyan))
                return std::string("no bottom border");
            // Nothing of an earlier box left on the screen: the pseudoconsole re-wraps one, on the next resize, into bars
            // across the screen (its full-width rows are marked wrapped), as an agent that cleared only below its box saw.
            int coloured = 0;
            for (const ViewRow& r : view)
                for (const Cell& cell : t.GetLine(r.line).cells)
                    if (cell.bg == magenta || cell.bg == cyan) { ++coloured; break; }
            return coloured == std::min(3, t.rows()) ? std::string() : std::to_string(coloured) + " rows with the box's colours";
        }, quietMs, seconds);
    };
    check("the stand-in agent started (is PowerShell there?)", "", 500, 120);  // it compiles a little first
    if (c.failed) return;
    c.pane.SendInput("hello");
    check("the stand-in agent, typed at", "hello");
    for (int z : kConPtyZooms) {
        c.Zoom(z);
        check("the stand-in agent, zoomed to " + std::to_string(z), "hello");
    }
}
#endif

int main() {
#ifdef _WIN32
    _putenv_s("TN_ERROR_LOG", "NUL");  // not the user's error log
#endif
    TestDrawnRows();
    TestFindDrawnCursor();
    TestPlaceDrawnCursor();
    TestGridFitsEveryPane();
    TestSplitPanesKeepThePrompt();
    TestPanesMeasuredInTheirOwnFont();
#ifdef _WIN32
    TestAgentBoxThroughTextSizes();
    TestAgentBoxAfterScrolling();
    TestAgentBoxThroughPaneSizes();
    TestAgentBoxWithFolds();
    TestConPtyPromptThroughTextSizes();
    TestConPtyAgentThroughTextSizes();
#endif
    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    if (g_failures == 0) std::printf("All visual tests passed\n");
    return g_failures == 0 ? 0 : 1;
}
