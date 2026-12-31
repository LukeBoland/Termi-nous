// Terminal session backends (ConPTY local shell and Win32 Serial COM port)
// plus PaneSession wrapper that ties a Terminal buffer to an active backend.
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <regex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "Config.h"
#include "Folds.h"
#include "PacedWriter.h"
#include "SyncGate.h"
#include "Terminal.h"

#ifdef _WIN32
#include "Win32Common.h"
#else
using HWND = void*;
#endif

namespace tn {

// Abstract session transport (ConPTY, Serial, and future SSH/SFTP/RDP/AI).
class ISession {
public:
    virtual ~ISession() = default;
    virtual bool Start(int cols, int rows, std::string* errorOut = nullptr) = 0;
    virtual void Write(const std::string& data) = 0;
    virtual void Resize(int cols, int rows) = 0;
    virtual void Terminate() = 0;
    virtual bool IsAlive() const = 0;
    virtual int ExitCode() const { return 0; }
    virtual uint32_t ProcessId() const { return 0; }  // the program in its pseudoconsole while it runs; 0: it has none
    virtual bool IsElevated() const { return false; }  // confirmed to be running with administrator rights
    virtual void* EmbeddedWindow() const { return nullptr; }  // another program's window shown in place of the terminal
    virtual void* PluginContext() const { return nullptr; }   // a plugin session's TnSessionIo context
};

// Makes the sessions of plugins' own profiles (ProfileType::Plugin). Set by whatever loads plugins.
using PluginSessionFactory = std::function<std::unique_ptr<ISession>(
    const Profile& profile, std::function<void(const char*, size_t)> onData, std::function<void(int)> onExit)>;
void SetPluginSessionFactory(PluginSessionFactory factory);

// A profile with shell integration added, when it is on and the shell is one Termi-nous knows how to: PowerShell
// (its prompt function wrapped, through -NoExit -EncodedCommand) and Command Prompt (its PROMPT). A command line that
// already runs a command or script of its own is left alone. `inheritedPrompt` is PROMPT as it would be inherited.
Profile WithShellIntegration(Profile profile, const std::string& inheritedPrompt);

#ifdef _WIN32
// A shell in a pseudoconsole of this process.
std::unique_ptr<ISession> CreateLocalSession(const Profile& profile, std::function<void(const char*, size_t)> onData,
                                             std::function<void(int)> onExit);
// Whether local sessions use Microsoft's pseudoconsole next to the program (conpty.dll and OpenConsole.exe) rather
// than the older one in Windows.
bool BundledConPtyInUse();
#endif

struct CompiledTrigger {
    Trigger spec;
    std::regex regex;
    mutable bool valid = false;  // turned off once it proves too complicated for a line of output
};

struct TriggerHighlight {
    int col = 0;
    int length = 0;
    uint32_t color = 0xFF5555;
};

// A single terminal pane combining the VT emulator, session transport, scroll/selection state,
// command history, regex triggers, and optional asciicast session recording.
// Where a program's own cursor was last seen while typing went to its pane (see PlaceDrawnCursor in PaneGrid.h). Some
// (Gemini CLI) stop drawing it when told the pane has lost the keyboard (focus reports, mode 1004), so the empty box
// goes where it was.
struct DrawnCursorMemory {
    int64_t line = -1;
    int col = -1;
    bool altScreen = false;
};

class PaneSession {
public:
    PaneSession(uint64_t id, const Profile& profile, int cols, int rows, int scrollback,
                const std::vector<Trigger>& triggers, const std::string& logDir, bool auditLogging = false);
    ~PaneSession();

    bool Start(HWND notifyHwnd, std::string* errorOut = nullptr);
    void Terminate();

    // Drain queued output from the reader thread into the VT emulator (call on UI thread), at most maxBytes of it.
    // Returns true if any output was processed.
    bool DrainOutput(bool isActivePane, std::string* triggerAlertOut = nullptr, size_t maxBytes = SIZE_MAX);
    // Output put into the terminal. Scrolled up, the view stays on the lines it shows while output arrives below
    // (until they leave the scrollback); at the bottom, it follows the output.
    void FeedOutput(const std::string& text);
    // Output is still queued after a DrainOutput that was given less than all of it. No message comes for it: the
    // window drains the rest a slice at a time, painting and taking keys in between.
    bool HasPendingOutput() {
        std::lock_guard<std::mutex> lock(outMutex_);
        return !pendingOut_.empty();
    }
    // How much output waits for the window before the reader stops reading, leaving the program to wait (as a pipe
    // makes it), rather than queueing more than can be shown: a flood such as `yes` kept the window from painting.
    static constexpr size_t kMaxPendingOutput = 1 << 20;

    // Send user input bytes to the underlying session (handles command history & serial options).
    void SendInput(const std::string& data);
    // A reply the terminal makes on its own, such as a focus report: written to the session, not to the history.
    void SendReport(const std::string& data) {
        if (session_ && session_->IsAlive()) session_->Write(data);
    }
    // A password or other secret: written to the session and nowhere else, not even the command history. The copy it
    // is given is wiped afterwards.
    void SendSecret(std::string data);
    // Send a complete command line (appends newline).
    void SendCommandLine(const std::string& cmd);

    void Resize(int cols, int rows);

    uint64_t id() const { return id_; }
    const Profile& profile() const { return profile_; }
    Terminal& terminal() { return term_; }
    const Terminal& terminal() const { return term_; }

    bool isAlive() const { return session_ && session_->IsAlive(); }
    uint32_t processId() const { return session_ ? session_->ProcessId() : 0; }
    bool isElevated() const { return session_ && session_->IsElevated(); }
    void SetCellSize(float width, float height) { term_.SetCellSize(width, height); }
    void* embeddedWindow() const { return session_ ? session_->EmbeddedWindow() : nullptr; }
    void* pluginContext() const { return session_ ? session_->PluginContext() : nullptr; }
    bool hasExited() const { return exited_; }
    int exitCode() const { return exitCode_; }

    // Where the program's own cursor was while typing went here, kept by the renderer.
    DrawnCursorMemory drawnCursor;

    // Scrollback viewport offset (0 = pinned to bottom, >0 = rows scrolled up).
    int scrollOffset() const { return scrollOffset_; }
    // What the pane shows, top to bottom: lines, and a placeholder row for each folded command's output.
    std::vector<ViewRow> ViewRows() const;
    int64_t ViewTotal() const;  // rows all of the scrollback and screen take, folded
    // Folding command output (from shell integration's marks). Each returns whether anything changed.
    bool ToggleFold(int64_t promptLine);
    bool ToggleLastFold();  // the last finished command with output
    bool FoldAll(bool fold);
    void ScrollBy(int deltaLines);
    void ScrollToBottom() { scrollOffset_ = 0; }
    void ScrollToTop();
    void ScrollToAbsLine(int64_t absLine);

    // Selection state (in absolute line coordinates).
    bool hasSelection() const { return hasSelection_; }
    bool blockSelection() const { return blockSelection_; }
    bool isSelectionEmpty() const { return selStartLine_ == selEndLine_ && selStartCol_ == selEndCol_; }
    void BeginSelection(int64_t absLine, int col, bool block);
    void UpdateSelection(int64_t absLine, int col);
    void ClearSelection() { hasSelection_ = false; }
    std::u32string SelectedText() const;
    bool IsCellSelected(int64_t absLine, int col) const;

    // Search state.
    void SetSearch(const std::u32string& query, bool caseSensitive);
    void ClearSearch();
    const std::u32string& searchQuery() const { return searchQuery_; }
    const std::vector<SearchMatch>& searchMatches() const { return searchMatches_; }
    int currentMatchIndex() const { return currentMatch_; }
    void NextMatch(int dir = 1);
    // Makes the match at that line and column (of the search set) the current one, and scrolls to it.
    void GoToMatch(int64_t line, int col);

    // Activity & bell indicators for background tabs/panes.
    bool hasUnreadActivity() const { return unreadActivity_; }
    bool hasBell() const { return bellPending_; }
    void ClearAlerts() { unreadActivity_ = false; bellPending_ = false; }
    // A desktop notification the program asked for since the last call (OSC 9 or OSC 777), if any.
    bool TakeNotification(std::string& title, std::string& body);
    // Shows output held back for a synchronized update that has gone on too long. True if there was any.
    bool FlushHeldOutput();

    // Per-session command history (for shells/serial without native history).
    const std::vector<std::string>& commandHistory() const { return cmdHistory_; }

    // Regex trigger highlights for a given absolute line.
    std::vector<TriggerHighlight> EvaluateTriggers(int64_t absLine, bool* notifyOut = nullptr,
                                                   std::string* problem = nullptr) const;

    // Asciicast v2 session recording (on demand or automatic via profile.logging).
    bool isRecording() const { return logStream_.is_open(); }
    const std::string& recordingPath() const { return recordingPath_; }
    bool StartRecording(std::string* errorOut = nullptr);
    void StopRecording();

    std::string DisplayTitle() const;

private:
    void OnRawDataFromThread(const char* data, size_t len);
    void OnExitFromThread(int code);
    void RecordInputCharForHistory(const std::string& data);
    void RecordInputForAudit(const std::string& data);
    // Whether the line being typed is a secret, going by the screen: a password is asked for, or what is typed isn't shown.
    bool TypingSecret() const;
    void LogAuditEvent(const std::string& type, const std::string& detail = {}, bool hasExit = false, int code = 0);
    void OpenLogFile(const std::string& logDir);
    void WriteLogEvent(const std::string& data);
    void WriteLogResize(int cols, int rows);

    std::vector<FoldRange> Ranges() const;
    int MaxScroll() const;
    // The line at the top of the view when scrolled up (-1 at the bottom), and the view put back on it after what
    // was shown changed, as output or a fold would move it: the offset counts from the bottom.
    int64_t TopLine() const;
    void KeepTop(int64_t topLine);

    uint64_t id_;
    Profile profile_;
    std::set<int64_t> folded_;  // by prompt line
    Terminal term_;
    std::unique_ptr<ISession> session_;
#ifdef _WIN32
    HWND notifyHwnd_ = nullptr;
#endif

    std::mutex outMutex_;
    std::string pendingOut_;
    std::string auditCwd_;  // under outMutex_: term_'s folder, for the thread that notes the session's end
    std::condition_variable outSpace_;  // pendingOut_ drained below kMaxPendingOutput, or closing_
    bool closing_ = false;              // under outMutex_: a reader waiting for room stops waiting
    std::thread::id uiThread_;          // output written there (a plugin echoing typing) is never held up
    std::atomic<bool> postPending_{false};
    std::atomic<bool> exited_{false};
    std::atomic<int> exitCode_{0};

    int scrollOffset_ = 0;

    bool hasSelection_ = false;
    bool blockSelection_ = false;
    int64_t selStartLine_ = 0, selEndLine_ = 0;
    int selStartCol_ = 0, selEndCol_ = 0;

    std::u32string searchQuery_;
    bool searchCase_ = false;
    std::vector<SearchMatch> searchMatches_;
    int currentMatch_ = -1;

    bool unreadActivity_ = false;
    bool bellPending_ = false;
    bool notifyPending_ = false;
    std::string notifyTitle_, notifyBody_;
    SyncGate sync_;

    std::string currentInputLine_;
    std::vector<std::string> cmdHistory_;

    std::vector<CompiledTrigger> triggers_;

    std::string logDir_;
    bool auditEnabled_ = false;
    std::atomic<bool> auditStarted_{false};
    std::atomic<bool> auditEnded_{false};
    std::string auditInputLine_;
    bool hiddenPrompt_ = false;    // a password was asked for when the line was begun
    bool plainTyping_ = false;     // the line came a key at a time, without keys that move about in it
    uint64_t typingSince_ = 0;     // when the line was begun
    std::string recordingPath_;
    std::ofstream logStream_;
    int64_t logStartTick_ = 0;
};

}  // namespace tn
