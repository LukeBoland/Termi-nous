// Portable VT/xterm terminal emulator: screen buffer, scrollback and escape-sequence parser.
// Has no Windows dependencies so it can be unit tested on any platform.
#pragma once
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace tn {

// Colour encoding: high byte = kind, low 24 bits = data.
//   kind 0: default (fg or bg depending on context)
//   kind 1: palette index (0..255) in low byte
//   kind 2: true colour 0xRRGGBB
using Color = uint32_t;
constexpr Color kDefaultColor = 0;
inline Color PaletteColor(int idx) { return (1u << 24) | static_cast<uint32_t>(idx & 0xFF); }
inline Color RgbColor(int r, int g, int b) {
    return (2u << 24) | (static_cast<uint32_t>(r & 0xFF) << 16) | (static_cast<uint32_t>(g & 0xFF) << 8) |
           static_cast<uint32_t>(b & 0xFF);
}
inline int ColorKind(Color c) { return static_cast<int>(c >> 24); }

enum Attr : uint16_t {
    kBold = 1 << 0,
    kFaint = 1 << 1,
    kItalic = 1 << 2,
    kUnderline = 1 << 3,
    kBlink = 1 << 4,
    kInverse = 1 << 5,
    kInvisible = 1 << 6,
    kStrike = 1 << 7,
    kWide = 1 << 8,          // first half of a double-width glyph
    kWideSpacer = 1 << 9,    // second half placeholder
    kDoubleUnderline = 1 << 10,
    kCurlyUnderline = 1 << 11,
    kDottedUnderline = 1 << 12,
    kDashedUnderline = 1 << 13,
    kAnyUnderline = kUnderline | kDoubleUnderline | kCurlyUnderline | kDottedUnderline | kDashedUnderline,
};

struct Cell {
    char32_t ch = U' ';
    Color fg = kDefaultColor;
    Color bg = kDefaultColor;
    Color underline = kDefaultColor;  // the text colour by default
    uint16_t attrs = 0;
    uint16_t link = 0;  // an OSC 8 hyperlink (see Terminal::LinkTarget), or 0
};

struct Line {
    std::vector<Cell> cells;
    bool wrapped = false;  // soft-wrapped into the next line
};

// Shell-integration (OSC 133) command block.
struct CommandMark {
    int64_t promptLine = -1;   // absolute line of prompt start (A)
    int64_t commandLine = -1;  // absolute line where command input began (B)
    int64_t outputLine = -1;   // absolute line where output began (C)
    int64_t endLine = -1;      // absolute line where command finished (D)
    int exitCode = -1;
    int commandColumn = -1;    // the column command input began at (B)
    // When the command started (Enter pressed at its prompt, or C) and finished (D), in ms of Terminal::clock;
    // 0 if not known. Last, as marks are made in order elsewhere.
    uint64_t startedMs = 0, finishedMs = 0;
};

struct SearchMatch {
    int64_t line;  // absolute line index
    int col;
    int length;
};

int CharWidth(char32_t cp);

// An image shown in the terminal (OSC 1337 File=, or Sixel): either the file as it came, for the renderer to decode,
// or pixels already decoded (0xAARRGGBB).
struct InlineImage {
    uint64_t id = 0;  // unique, for caching what is drawn
    uint32_t kittyId = 0;  // the id a Kitty graphics program gave it, or 0
    int pixelWidth = 0, pixelHeight = 0;
    std::string file;
    std::vector<uint32_t> pixels;
    // The memory it takes, once drawn: a file is decoded for that.
    size_t Bytes() const { return file.size() + static_cast<size_t>(pixelWidth) * static_cast<size_t>(pixelHeight) * 4; }
};

// Where one is: its top-left cell, and its size in device-independent pixels and in cells.
struct ImagePlacement {
    std::shared_ptr<const InlineImage> image;
    int64_t line = 0;  // absolute
    int col = 0;
    float width = 0, height = 0;
    int cols = 0, rows = 0;
    bool alt = false;  // on the alternate screen
};

class Terminal {
public:
    Terminal(int cols, int rows, size_t maxScrollback = 10000);

    // Feed raw bytes (UTF-8) from the child process.
    void Feed(const char* data, size_t len);
    void Feed(const std::string& s) { Feed(s.data(), s.size()); }

    // A change of width re-wraps the main screen and its scrollback (reflow): lines the terminal wrapped are joined
    // and wrapped again at the new width, the cursor, marks and images following their text. Lines that fit are cut
    // or padded, as are those of the alternate screen. The main screen is re-wrapped while the alternate one shows
    // too, its cursor being the one saved as the program switched.
    void Resize(int cols, int rows);
    // Where a line (absolute) before the last Resize is after it; unchanged when it didn't reflow.
    int64_t RemapLine(int64_t oldAbsLine) const;
    void Reset();

    int cols() const { return cols_; }
    int rows() const { return rows_; }

    // Absolute line addressing covers scrollback + screen.
    int64_t firstLine() const { return dropped_; }
    int64_t lineCount() const { return static_cast<int64_t>(ActiveScrollback().size()) + rows_; }
    int64_t endLine() const { return dropped_ + lineCount(); }
    int64_t screenTop() const { return dropped_ + static_cast<int64_t>(ActiveScrollback().size()); }
    const Line& GetLine(int64_t absLine) const;
    std::u32string LineText(int64_t absLine, bool trimRight = true) const;
    // The line as UTF-8 (trailing spaces trimmed), with the cell each byte is drawn in: cellOfByte[i] is the first
    // cell of the character byte i belongs to, cellEndOfByte[i] one past its last cell (2 cells for a wide one). A
    // match found in the text is drawn from cellOfByte[start] to cellEndOfByte[end - 1].
    std::string LineUtf8(int64_t absLine, std::vector<int>& cellOfByte, std::vector<int>& cellEndOfByte) const;

    int cursorX() const { return cx_; }
    int cursorY() const { return cy_; }
    int64_t cursorLine() const { return AbsCursorLine(); }  // absolute
    bool cursorVisible() const { return cursorVisible_; }
    bool appCursorKeys() const { return appCursorKeys_; }
    bool bracketedPaste() const { return bracketedPaste_; }
    bool altScreen() const { return usingAlt_; }
    bool mouseReporting() const { return mouseMode_ != 0; }
    bool focusReporting() const { return focusReporting_; }      // mode 1004: tell the program of focus changes
    bool synchronizedOutput() const { return syncOutput_; }      // mode 2026: inside an update to show whole
    // The Kitty keyboard protocol's flags in force (1: disambiguate, 2: report event types, 4: alternate keys,
    // 8: report all keys as escape codes, 16: associated text), or 0 for the usual encoding.
    int keyboardFlags() const { return (usingAlt_ ? altKeyFlags_ : keyFlags_).empty() ? 0 : (usingAlt_ ? altKeyFlags_ : keyFlags_).back(); }
    // Where an OSC 8 hyperlink leads, by the id in Cell::link; "" for none.
    const std::string& LinkTarget(uint16_t id) const;
    // Images shown, on either screen (ImagePlacement::alt says which), and the size of a cell they are measured
    // against, which the renderer sets.
    const std::vector<ImagePlacement>& images() const { return images_; }
    void SetCellSize(float width, float height);
    // OSC 9;4 progress: state 0 none, 1 normal, 2 error, 3 indeterminate, 4 paused; value 0 to 100.
    int progressState() const { return progressState_; }
    int progressValue() const { return progressValue_; }

    const std::string& title() const { return title_; }
    const std::string& workingDirectory() const { return cwd_; }
    const std::vector<CommandMark>& commandMarks() const { return marks_; }
    // How many prompts the shell has marked (OSC 133 A), ever: not reset when marks are cleared with the screen.
    uint32_t promptCount() const { return promptCount_; }
    // The exit code of the command that finished just before the latest prompt (OSC 133 D with one, then A), or -1 if
    // it gave none.
    int lastExitCode() const { return lastExitCode_; }
    uint64_t version() const { return version_; }

    // Text extraction. Columns are inclusive start, exclusive end.
    std::u32string GetText(int64_t startLine, int startCol, int64_t endLine, int endCol, bool block) const;
    std::u32string GetAllText() const;
    // The command typed at a mark's prompt (from B, over the lines it wrapped onto); empty if it has none.
    std::u32string CommandText(const CommandMark& m) const;
    // Enter was pressed: the command at the prompt (marked B, not yet started) starts now. For shells that don't
    // mark where output starts (C), such as PowerShell and Command Prompt with Termi-nous's integration.
    void NoteCommandStarted();

    std::vector<SearchMatch> Search(const std::u32string& needle, bool caseSensitive) const;

    // Callbacks.
    std::function<void(const std::string&)> onResponse;  // bytes to send back to the child
    std::function<void()> onBell;
    std::function<void(const std::string&)> onTitle;
    // A desktop notification the program asked for (OSC 9 with a message, or OSC 777 notify). The title may be "".
    std::function<void(const std::string& title, const std::string& body)> onNotify;
    // Milliseconds from any fixed point, for how long commands take; a steady clock if not set (tests set it).
    std::function<uint64_t()> clock;

private:
    enum class State { Ground, Escape, EscapeIntermediate, Csi, Osc, OscEscape, Dcs, DcsEscape, Charset };

    std::deque<Line>& ActiveScrollback() { return usingAlt_ ? altScrollback_ : scrollback_; }
    const std::deque<Line>& ActiveScrollback() const { return usingAlt_ ? altScrollback_ : scrollback_; }

    Line BlankLine() const;
    Cell BlankCell() const;
    void ProcessCodepoint(char32_t cp);
    void Print(char32_t cp);
    void Execute(char32_t c);
    void EscDispatch(char32_t final);
    void CsiDispatch(char32_t final);
    void OscDispatch();
    void Sgr();

    void LineFeed();
    void ReverseIndex();
    void ScrollUp(int top, int bottom, int n);
    void ScrollDown(int top, int bottom, int n);
    void ClampCursor();
    void ReflowMain(int cols, int rows);  // the main screen and scrollback re-wrapped at a new width (see Resize)
    void EraseInDisplay(int mode);
    void EraseInLine(int mode);
    void InsertChars(int n);
    void DeleteChars(int n);
    void EraseChars(int n);
    void SetMode(int mode, bool priv, bool on);
    void SwitchAltScreen(bool on, bool saveCursor);
    void SaveCursor();
    void RestoreCursor();
    int Param(size_t i, int def) const;
    int64_t AbsCursorLine() const { return screenTop() + cy_; }
    void Touch() { ++version_; }
    uint64_t Now() const;

    int cols_, rows_;
    size_t maxScrollback_;
    std::vector<Line> screen_;
    std::vector<Line> altScreen_;
    std::deque<Line> scrollback_;
    std::deque<Line> altScrollback_;  // always empty; keeps accessor simple
    int64_t dropped_ = 0;
    // The last reflow: from the absolute line remapBase_ on, where each line went (absolute); empty if none.
    int64_t remapBase_ = 0;
    std::vector<int64_t> remap_;

    int cx_ = 0, cy_ = 0;
    bool pendingWrap_ = false;
    int scrollTop_ = 0, scrollBottom_ = 0;
    Cell pen_;
    bool cursorVisible_ = true;
    bool appCursorKeys_ = false;
    bool bracketedPaste_ = false;
    bool autoWrap_ = true;
    bool originMode_ = false;
    bool insertMode_ = false;
    bool usingAlt_ = false;
    int mouseMode_ = 0;
    bool decGraphics_ = false;
    bool focusReporting_ = false;
    bool syncOutput_ = false;
    std::vector<int> keyFlags_, altKeyFlags_;  // Kitty keyboard protocol: a stack for each screen
    std::vector<std::string> links_{std::string()};  // OSC 8 targets; 0 is none
    std::map<std::string, uint16_t> linkIds_;
    int progressState_ = 0, progressValue_ = 0;
    std::string dcsBuffer_;
    std::vector<ImagePlacement> images_;
    float cellWidth_ = 8.0f, cellHeight_ = 16.0f;
    void DcsDispatch();
    void KittyGraphics(const std::string& command);  // APC G ...
    // Kitty graphics: images sent and kept by id, and one being sent in pieces.
    std::map<uint32_t, std::shared_ptr<InlineImage>> kittyImages_;
    std::string kittyPending_, kittyPendingControl_;
    void ShowImage(std::shared_ptr<InlineImage> image, float width, float height);
    void PruneImages();               // those whose lines have gone, or that take too much memory
    void DropImagesAt(int64_t line, int col);  // text printed over one removes it
    int ModeStatus(int mode, bool priv) const;  // for DECRQM: 1 set, 2 reset, 0 unknown
    char32_t lastPrinted_ = U' ';

    struct Saved { int x = 0, y = 0; Cell pen; bool originMode = false; bool decGraphics = false; } saved_, altSaved_;

    // Parser state.
    State state_ = State::Ground;
    std::vector<int> params_;
    std::vector<bool> subParams_;  // whether each parameter came after ':', as part of the one before
    bool nextIsSub_ = false;
    bool paramHasValue_ = false;
    std::string intermediates_;
    char privateMarker_ = 0;
    std::string oscBuffer_;
    // UTF-8 decoder state.
    char32_t utfCp_ = 0;
    int utfNeed_ = 0, utfMore_ = 0;

    std::string title_;
    std::string cwd_;
    std::vector<CommandMark> marks_;
    uint32_t promptCount_ = 0;
    int lastExitCode_ = -1;
    int pendingExitCode_ = -1;  // from the latest D, until the prompt after it
    uint64_t version_ = 0;
    std::vector<bool> tabStops_;
};

}  // namespace tn
