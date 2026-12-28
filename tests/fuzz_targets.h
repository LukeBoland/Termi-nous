// Every parser of input from outside Termi-nous, as a fuzz target: a function taking any bytes, and examples of
// what it is meant to read (seeds) for mutations to start from. Used by robustness_tests.cpp (edge cases and seeded
// mutations, under the debug heap's leak and overrun checks, or AddressSanitizer) and fuzz_main.cpp (libFuzzer).
//
// Outside input means: what a program in a session prints (the terminal), what servers send (telnet, FTP, SFTP,
// VNC, TFTP, the AI providers), what other programs print that a plugin reads (docker, az, aws, gcloud, the password
// managers' CLIs, wsl), files a user may have edited or been given (settings, colour schemes, known_hosts, keys),
// and what other processes hand Termi-nous (its command line, a second copy's launch request),
// and what comes back from a git repository (restored settings, git's own messages).
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <windows.h>
#include <process.h>
#include <shellapi.h>

#include "../plugins/agents/Agents.h"
#include "../plugins/assistant/AiCore.h"
#include "../plugins/assistant/Markdown.h"
#include "../plugins/cloud/CloudDiscovery.h"
#include "../plugins/containers/Containers.h"
#include "../plugins/dosbox/DosBox.h"
#include "../plugins/everything/EverythingIpc.h"
#include "../plugins/ftp/FtpCore.h"
#include "../plugins/webconsoles/WcCore.h"
#include "../plugins/inspector/Highlight.h"
#include "../plugins/inspector/Markdown.h"
#include "../plugins/inspector/Rtf.h"
#include "../plugins/inspector/Structured.h"
#include "../plugins/rcon/RconCore.h"
#include "../plugins/rdp/RdpHosts.h"
#include "../plugins/serial/SerialConfig.h"
#include "../plugins/ssh/PrSync.h"
#include "../plugins/ssh/SshConfig.h"
#include "../plugins/ssh/SshKeys.h"
#include "../plugins/ssh/Sftp.h"
#include "../plugins/telnet/Telnet.h"
#include "../plugins/telnet/TelnetHosts.h"
#include "../plugins/tftp/Tftp.h"
#include "../plugins/scanner/Scan.h"
#include "../plugins/netmap/Controllers.h"
#include "../plugins/netmap/Map.h"
#include "../plugins/netmap/Snmp.h"
#include "../plugins/transfer/FileTransfer.h"
#include "../plugins/vault/VaultParse.h"
#include "../plugins/vnc/Inflate.h"
#include "../plugins/vnc/Rfb.h"
#include "../plugins/vnc/VncHosts.h"
#include "../plugins/ssh/SftpDrag.h"
#include "../plugins/ssh/SshCommon.h"
#include "Accessibility.h"
#include "AgentAccess.h"
#include "AuditLog.h"
#include "Config.h"
#include "ConnectionBook.h"
#include "FileNames.h"
#include "HostLookup.h"
#include "FileSearch.h"
#include "IconPack.h"
#include "Images.h"
#include "Json.h"
#include "MoreSettings.h"
#include "PaneDiff.h"
#include "PaneGrid.h"
#include "Paste.h"
#include "SearchAll.h"
#include "SecretVault.h"
#include "Secrets.h"
#include "Session.h"
#include "SettingsRepository.h"
#include "ShellIntegration.h"
#include "ShellPaths.h"
#include "SyncGate.h"
#include "Timezone.h"
#include "Terminal.h"
#include "Theme.h"
#include "Updater.h"
#include "Utf.h"
#include "Workspace.h"
#include "WtImport.h"
#include "../plugins/python/Pythons.h"

namespace tn::fuzz {

// A string of a literal's bytes, NULs and all, without the NUL the compiler adds at the end.
template <size_t N>
std::string Bytes(const char (&literal)[N]) {
    return std::string(literal, N - 1);
}

inline std::string Str(const uint8_t* data, size_t size) {
    return data && size ? std::string(reinterpret_cast<const char*>(data), size) : std::string();
}

// Splits the input at a point it chooses itself (its first byte), so that state kept between calls is exercised.
inline size_t SplitPoint(const uint8_t* data, size_t size) { return size ? data[0] % (size + 1) : 0; }

// --- The terminal: what programs print, in any pieces ---
inline void Terminal(const uint8_t* data, size_t size) {
    tn::Terminal t(40, 12, 200);
    size_t at = 0, step = 1;
    while (at < size) {
        const size_t n = std::min(step, size - at);
        t.Feed(reinterpret_cast<const char*>(data) + at, n);
        at += n;
        step = step * 3 % 97 + 1;  // pieces of many sizes, splitting sequences anywhere
        if (at % 7 == 3) t.Resize(10 + static_cast<int>(at % 70), 3 + static_cast<int>(at % 30));
    }
    t.Feed(nullptr, 0);
    t.Resize(1, 1);
    t.Feed(reinterpret_cast<const char*>(data), size);
}

// What is read back from a terminal, whatever was printed: its text for copying, searching, comparing, saving and
// screen readers, the folds of its commands' output, and the triggers' colours.
inline void ReadPane(tn::PaneSession& pane) {
    const tn::Terminal& t = pane.terminal();
    const int64_t first = t.firstLine(), end = t.endLine();
    const auto rows = pane.ViewRows();
    if (static_cast<int>(rows.size()) > t.rows()) std::abort();
    for (const tn::ViewRow& row : rows)
        if (row.line < first || row.line >= end || row.hidden < 0 || row.line + row.hidden > end) std::abort();
    for (int64_t line = first - 2; line < end + 2; ++line) {
        (void)t.LineText(line);
        for (const tn::TriggerHighlight& h : pane.EvaluateTriggers(line))
            if (h.col < 0 || h.length < 0 || h.col + h.length > t.cols()) std::abort();
    }
    for (const tn::CommandMark& mark : t.commandMarks()) {
        (void)t.CommandText(mark);
        (void)tn::OutcomeText(mark);
    }
    for (const tn::ImagePlacement& image : t.images())
        if (!image.image || (!image.image->pixels.empty() && image.image->pixels.size() !=
                                 static_cast<size_t>(image.image->pixelWidth) * static_cast<size_t>(image.image->pixelHeight)))
            std::abort();
    for (bool block : {false, true}) {
        pane.BeginSelection(end + 1, t.cols() + 5, block);
        pane.UpdateSelection(first - 1, -3);
        (void)pane.SelectedText();
        (void)pane.IsCellSelected(first, 0);
    }
    pane.SetSearch(U"e", false);
    pane.NextMatch(-1);
    (void)tn::SearchTerminals({&t}, U"a");
    int64_t line = 0;
    int col = 0;
    if (tn::FindDrawnCursor(t, line, col) && (line < first || line >= end || col < 0 || col >= t.cols())) std::abort();
    const tn::AccessibleSnapshot snap = tn::BuildTerminalSnapshot(t);
    const int length = static_cast<int>(snap.text.size());
    for (auto unit : {tn::AccessibleTextUnit::Character, tn::AccessibleTextUnit::Word, tn::AccessibleTextUnit::Line,
                      tn::AccessibleTextUnit::Document})
        for (int at : {-1, 0, snap.cursorOffset, snap.visibleStart, length, length + 1}) {
            int from = at, to = at;
            tn::ExpandAccessibleRange(snap.text, from, to, unit);
            if (from < 0 || to < from || to > length) std::abort();
            for (int by : {-3, 1}) {
                const int moved = tn::MoveAccessibleOffset(snap.text, at, unit, by);
                if (moved < 0 || moved > length) std::abort();
            }
        }
}

inline void Screens(const uint8_t* data, size_t size) {
    const std::string text = Str(data, size);
    const size_t split = SplitPoint(data, size);
    tn::Trigger trigger;
    trigger.pattern = "error|\\w+@\\w+";
    trigger.hasColor = trigger.notify = true;
    tn::PaneSession pane(1, tn::Profile(), 12 + static_cast<int>(size % 60), 6, 60, {trigger}, "");
    tn::SyncGate gate;
    pane.FeedOutput(gate.Pass(text.substr(0, split), 1000));
    ReadPane(pane);
    const std::vector<std::u32string> before = tn::LogicalLines(pane.terminal());
    pane.FoldAll(true);
    pane.ScrollToTop();
    pane.FeedOutput(gate.Pass(text.substr(split), 1500));
    pane.FeedOutput(gate.Expire(5000));
    pane.FoldAll(true);
    pane.Resize(7, 4);
    ReadPane(pane);
    pane.ToggleLastFold();
    pane.Resize(90, 9);
    ReadPane(pane);
    const std::vector<std::u32string> after = tn::LogicalLines(pane.terminal());
    const std::vector<tn::DiffLine> diff = tn::DiffLines(before, after);
    const tn::DiffCounts counts = tn::CountDiff(diff);
    if (counts.removed + counts.same != before.size() || counts.added + counts.same != after.size()) std::abort();
    (void)tn::RenderDiff(diff, pane.DisplayTitle(), "b");
    (void)tn::SessionText(pane.terminal());
    std::tm when{};
    when.tm_mday = 1;
    (void)tn::SessionFileName(pane.DisplayTitle(), pane.terminal().workingDirectory(), when);
    std::string title, body;
    (void)pane.TakeNotification(title, body);
}

// Text that ends up typed into a shell, on a command line, in a file's name or in a log: what is pasted or dropped, the
// folder a program says it is in, and the commands an AI model suggests.
inline void ShellText(const uint8_t* data, size_t size) {
    const std::string text = Str(data, size);
    const std::wstring wide = tn::Utf8ToWide(text);
    (void)tn::WideToUtf8(tn::TrimPastedLine(wide));
    (void)tn::WideToUtf8(std::wstring(text.begin(), text.end()));
    using tn::filesearch::ShellKind;
    for (ShellKind shell : {ShellKind::Cmd, ShellKind::PowerShell, ShellKind::Wsl, ShellKind::GitBash, ShellKind::Other}) {
        (void)tn::filesearch::DroppedPath(text, shell);
        (void)tn::filesearch::CdCommand(text, shell);
    }
    (void)tn::filesearch::ShellOf("", text);
    const std::string name = tn::WindowsFileName(text);
    if (name.empty() || name.find_first_of("\\/:") != std::string::npos) std::abort();
    (void)tn::RedactSecrets(text);
    (void)tn::ai::RiskyCommand(text);
    if (tn::ai::PlainCommand(text) && text.find_first_of("\r\n\x1b") != std::string::npos) std::abort();
    (void)tn::ai::CommandFromAnswer(text);
    tn::AuditEvent event;
    event.type = "command";
    event.detail = event.cwd = event.profile = text;
    tn::Json line;
    if (const std::string audit = tn::FormatAuditLine(event); !tn::Json::Parse(audit, line)) std::abort();
    const size_t split = SplitPoint(data, size);
    (void)tn::folders::WindowsFolder(text, "Ubuntu");
    (void)tn::folders::DistroOf(text);
    (void)tn::agents::OllamaModelName(text);
    (void)tn::agents::GgufModelName(text);
    (void)tn::agents::ComposeCommandLine("claude", tn::agents::CleanFlags(text.substr(0, split)), text.substr(split));
    (void)tn::CleanWorkspaceName(text);
}

inline void Json(const uint8_t* data, size_t size) {
    tn::Json out;
    std::string error;
    // SSH options as typed in a host's box.
    for (const std::string& option : tn::ParseSshOptions(Str(data, size))) (void)tn::ValidateSshOption(option);
    if (tn::Json::Parse(Str(data, size), out, &error)) {
        (void)out.Dump(2);
        const tn::Settings settings = tn::ParseSettings(out);  // settings.json that parses, whatever it holds
        (void)settings.SchemeFor(settings.DefaultProfile());
        (void)tn::BuildSections(settings.profiles, {}, settings.sectionOrder, settings.hiddenSections);
        (void)tn::JumpListTasks(settings.profiles, 10, settings.sectionOrder);
        // Saving one setting edits the file's text: the result, if it can be read, has that setting, and all others as before.
        tn::Json edited;
        if (out.isObject() && tn::Json::Parse(tn::SetTopLevelJson(Str(data, size), "hosts", tn::Json("new")), edited)) {
            if (edited["hosts"].asString() != "new") abort();
            for (size_t i = 0; i < out.objectSize(); ++i)
                if (out.keyAt(i) != "hosts" && edited[out.keyAt(i)].Dump(0) != out.valueAt(i).Dump(0)) abort();
        }
        std::vector<std::string> warnings;
        const tn::SshSettings ssh = tn::LoadSshSettings(out["hosts"], out["tunnels"], &warnings);
        // Whatever a host it accepts holds (options included), its command line splits back into ssh's words with the
        // host last: nothing in it can add a word or end a quote early.
        for (const tn::Host& h : ssh.hosts)
            if (tn::SftpCommandLine(tn::HostCommandLine(h)).empty()) abort();
        (void)tn::LoadRdpHosts(out["rdpHosts"], &warnings);
        (void)tn::LoadVncHosts(out["vncHosts"], &warnings);
    }
    // GitHub's answer about the newest release: whatever it holds, a release it accepts downloads only from this
    // project's releases, into a file name of its own, and has a SHA-256 to check it against.
    tn::update::Release release;
    if (tn::update::ParseLatestRelease(Str(data, size), release, error) &&
        (!tn::update::TrustedDownloadUrl(release.assetUrl) || !tn::update::IsSha256Hex(release.sha256) ||
         release.assetName.find_first_of("/\\:") != std::string::npos || release.assetSize == 0))
        abort();
    (void)tn::update::NotesSummary(Str(data, size), 64);
    (void)tn::update::CompareVersions(Str(data, size), "0.1.3 beta");
}

inline void Sixel(const uint8_t* data, size_t size) {
    std::vector<uint32_t> pixels;
    int w = 0, h = 0;
    (void)tn::DecodeSixel(Str(data, size), size % 2 == 1, 0xFF000000u, pixels, w, h);
}

inline void ITermFile(const uint8_t* data, size_t size) {
    tn::ITermFile f;
    if (tn::ParseITermFile(Str(data, size), f)) {
        int w = 0, h = 0;
        (void)tn::ImageFileSize(f.data, w, h);
    }
    int w = 0, h = 0;
    (void)tn::ImageFileSize(Str(data, size), w, h);  // PNG, JPEG, GIF headers
}

inline void Telnet(const uint8_t* data, size_t size) {
    tn::TelnetCodec codec(80, 24);
    std::string reply;
    const size_t split = SplitPoint(data, size);
    (void)codec.Receive(reinterpret_cast<const char*>(data), split, reply);
    (void)codec.Receive(reinterpret_cast<const char*>(data) + split, size - split, reply);
    (void)codec.Receive(nullptr, 0, reply);
    (void)codec.Resize(132, 50);
}

inline void FtpReplies(const uint8_t* data, size_t size) {
    const std::string text = Str(data, size);
    tn::ftp::ReplyReader reader;
    tn::ftp::Reply reply;
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string::npos) end = text.size();
        (void)reader.Feed(text.substr(start, end - start), reply);
        start = end + 1;
    }
    std::string host;
    int port = 0;
    (void)tn::ftp::ParsePasv(text, host, port);
    (void)tn::ftp::ParseEpsv(text, port);
    (void)tn::ftp::ParsePwd(text);
    (void)tn::ftp::ParseFeatures(text);
    (void)tn::ftp::ParseMlsdTime(text);
    std::time_t when = 0;
    (void)tn::update::ParseCheckTime(text, when);
}

inline void FtpListing(const uint8_t* data, size_t size) {
    const std::string text = Str(data, size);
    (void)tn::ftp::ParseListing(text, false, 1700000000);
    (void)tn::ftp::ParseListing(text, true, 1700000000);
}

// SFTP: the client against a server that answers with these bytes.
class BytesTransport : public tn::SftpTransport {
public:
    BytesTransport(const uint8_t* data, size_t size) : data_(data), size_(size) {}
    bool Write(const std::string&) override { return true; }
    bool Read(char* out, size_t n) override {
        if (n > size_ - at_) return false;
        if (n) std::memcpy(out, data_ + at_, n);
        at_ += n;
        return true;
    }

private:
    const uint8_t* data_;
    size_t size_, at_ = 0;
};

inline void Sftp(const uint8_t* data, size_t size) {
    BytesTransport transport(data, size);
    tn::SftpClient client(transport);
    std::string error, path;
    if (!client.Init(error)) return;
    (void)client.RealPath(".", path, error);
    tn::SftpAttrs attrs;
    (void)client.Stat("/x", attrs, error);
    std::vector<tn::SftpEntry> entries;
    (void)client.List("/", entries, error);
    tn::sftp::Reader r(reinterpret_cast<const char*>(data), size);
    while (r.ok() && r.left()) {
        (void)r.Str();
        (void)r.Attrs();
    }
}

// SFTP's transfers: a server that answers each request in turn with what the input says, under the id asked for.
// An answer is its type, a length (two bytes) and that many bytes of body.
class AnsweringTransport : public tn::SftpTransport {
public:
    AnsweringTransport(const uint8_t* data, size_t size) : left_(Str(data, size)) {}
    bool Write(const std::string& packet) override {
        if (packet.size() >= 9) ids_.push_back(packet.substr(5, 4));
        return true;
    }
    bool Read(char* out, size_t n) override {
        if (pending_.empty()) {
            if (ids_.empty() || left_.size() < 3) return false;
            const size_t length = std::min<size_t>(static_cast<uint8_t>(left_[1]) << 8 | static_cast<uint8_t>(left_[2]), left_.size() - 3);
            const uint32_t whole = static_cast<uint32_t>(length + 5);
            for (int shift = 24; shift >= 0; shift -= 8) pending_ += static_cast<char>(whole >> shift);
            pending_ += left_[0] + ids_.front() + left_.substr(3, length);
            ids_.erase(ids_.begin());
            left_.erase(0, 3 + length);
        }
        if (n > pending_.size()) return false;
        std::memcpy(out, pending_.data(), n);
        pending_.erase(0, n);
        return true;
    }

private:
    std::string left_, pending_;
    std::vector<std::string> ids_;
};

inline std::filesystem::path& ScratchFolder();

inline void SftpFiles(const uint8_t* data, size_t size) {
    if (!size) return;
    std::error_code ec;
    const std::filesystem::path folder = ScratchFolder() / "sftp";
    std::filesystem::create_directories(folder, ec);
    AnsweringTransport transport(data + 1, size - 1);
    tn::SftpClient client(transport);
    std::string error;
    tn::SftpClient::TreeCount count;
    if (data[0] % 3 == 0) {
        (void)client.Download("/x", folder / "x", {}, error);
    } else if (data[0] % 3 == 1) {
        (void)client.DownloadFolder("/x", folder / "tree", {}, count, error);
        // Nothing the server names lands outside the folder: only what was made here is there.
        for (const auto& entry : std::filesystem::directory_iterator(folder, ec))
            if (entry.path().filename() != "tree" && entry.path().filename() != "x") std::abort();
    } else {
        std::vector<tn::SftpEntry> entries;
        std::vector<tn::RemoteDragItem> items;
        int skipped = 0;
        if (client.List("/x", entries, error)) (void)tn::CollectDragItems(client, "/x", entries, items, skipped, error, 100);
        for (const tn::RemoteDragItem& item : items)
            if (item.relative.empty() || item.relative.size() >= 260 || item.relative[0] == L'\\' || item.relative.find(L':') != std::wstring::npos ||
                (L"\\" + item.relative + L"\\").find(L"\\..\\") != std::wstring::npos)
                std::abort();
        (void)client.MakeFolder("/y", error);
    }
    std::filesystem::remove_all(folder, ec);
}

// VNC: the handshake and then the server's messages, from these bytes.
class BytesReader : public tn::RfbReader {
public:
    BytesReader(const uint8_t* data, size_t size) : data_(data), size_(size) {}
    bool Read(void* out, size_t n) override {
        if (n > size_ - at_) return false;
        if (n) std::memcpy(out, data_ + at_, n);
        at_ += n;
        return true;
    }

private:
    const uint8_t* data_;
    size_t size_, at_ = 0;
};

class NullWriter : public tn::RfbWriter {
public:
    bool Write(const void*, size_t) override { return true; }
};

inline void Rfb(const uint8_t* data, size_t size) {
    BytesReader in(data, size);
    NullWriter out;
    tn::RfbServerInfo info;
    std::string error;
    const auto result = tn::RfbHandshake(in, out, [](std::string& p) { p = "secret"; return true; }, info, error);
    if (result != tn::RfbHandshakeResult::Ok) return;
    tn::RfbScreen screen;
    screen.Resize(info.width, info.height);
    tn::Inflater zlib;
    tn::RfbServerEvent event;
    for (int i = 0; i < 64 && tn::RfbReadServerMessage(in, screen, event, error, &zlib); ++i) {
    }
}

// The server's messages alone, on a screen of a size the input chooses.
inline void RfbMessages(const uint8_t* data, size_t size) {
    if (size < 2) return;
    BytesReader in(data + 2, size - 2);
    tn::RfbScreen screen;
    screen.Resize(1 + data[0] % 200, 1 + data[1] % 200);
    tn::Inflater zlib;
    tn::RfbServerEvent event;
    std::string error;
    for (int i = 0; i < 64 && tn::RfbReadServerMessage(in, screen, event, error, &zlib); ++i)
        if (event.type == tn::RfbServerEvent::CutText) (void)tn::Utf16ToRfbText(tn::RfbTextToUtf16(event.cutText));
}

inline void Inflate(const uint8_t* data, size_t size) {
    tn::Inflater inflater;
    std::vector<uint8_t> out;
    std::string error;
    const size_t split = SplitPoint(data, size);
    if (inflater.Feed(data, split, out, error)) (void)inflater.Feed(data + split, size - split, out, error);
    inflater.Reset();
    (void)inflater.Feed(nullptr, 0, out, error);
}

inline void Tftp(const uint8_t* data, size_t size) {
    const char* p = reinterpret_cast<const char*>(data);
    tn::tftp::Request r;
    if (tn::tftp::ParseRequest(p, size, r)) (void)tn::tftp::Negotiate(r, 123456);
    (void)tn::tftp::OpcodeOf(p, size);
    (void)tn::tftp::Block(p, size);
    (void)tn::tftp::ErrorMessage(p, size);
    (void)tn::tftp::FromNetascii(Str(data, size));
    std::filesystem::path out;
    std::string why;
    (void)tn::tftp::ResolvePath(std::filesystem::temp_directory_path() / "tn-fuzz-tftp-root", Str(data, size), out, why);
}

// File transfers: a receiver of each protocol given these bytes as what the other end sent, into a scratch folder.
inline std::filesystem::path& ScratchFolder() {
    // One for each process: several run at once.
    static std::filesystem::path folder = std::filesystem::temp_directory_path() / ("tn-fuzz-xfer-" + std::to_string(_getpid()));
    return folder;
}

inline void Transfers(const uint8_t* data, size_t size) {
    std::error_code ec;
    std::filesystem::create_directories(ScratchFolder(), ec);
    const tn::xfer::Protocol which[] = {tn::xfer::Protocol::XModem, tn::xfer::Protocol::XModem1K,
                                        tn::xfer::Protocol::YModem, tn::xfer::Protocol::ZModem};
    tn::xfer::ReceiveOptions options;
    options.folder = ScratchFolder();
    const auto p = which[size ? data[0] % 4 : 0];
    auto receiver = tn::xfer::MakeReceiver(p, options);
    uint64_t now = 0;
    receiver->Start(now);
    size_t at = 0, step = 1;
    while (at < size && !receiver->status().finished) {
        const size_t n = std::min(step, size - at);
        receiver->Received(reinterpret_cast<const char*>(data) + at, n, now += 10);
        (void)receiver->TakeOutgoing();
        at += n;
        step = step * 5 % 1031 + 1;
    }
    receiver->Tick(now + 600000);
    receiver->Cancel("done");
    (void)tn::xfer::LooksLikeZmodemSend(std::string_view(reinterpret_cast<const char*>(data), size));
    (void)tn::xfer::LooksLikeZmodemReceive(std::string_view(reinterpret_cast<const char*>(data), size));
    (void)tn::xfer::SafeFileName(Str(data, size));
    (void)tn::xfer::HexLines(reinterpret_cast<const char*>(data), size);
    for (const auto& f : receiver->written()) std::filesystem::remove(f, ec);
}

// A sender of each protocol, its replies from these bytes.
inline void TransferSender(const uint8_t* data, size_t size) {
    std::error_code ec;
    std::filesystem::create_directories(ScratchFolder(), ec);
    const auto file = ScratchFolder() / "send.bin";
    if (!std::filesystem::exists(file)) {
        std::string body(3000, 'x');
        FILE* f = nullptr;
        if (_wfopen_s(&f, file.c_str(), L"wb") == 0 && f) {
            fwrite(body.data(), 1, body.size(), f);
            fclose(f);
        }
    }
    const tn::xfer::Protocol which[] = {tn::xfer::Protocol::XModem, tn::xfer::Protocol::XModem1K,
                                        tn::xfer::Protocol::YModem, tn::xfer::Protocol::ZModem};
    auto sender = tn::xfer::MakeSender(which[size ? data[0] % 4 : 0], {file});
    uint64_t now = 0;
    sender->Start(now);
    for (size_t at = 1; at < size && !sender->status().finished; ++at) {
        sender->Received(reinterpret_cast<const char*>(data) + at, 1, now += 10);
        (void)sender->TakeOutgoing();
    }
    sender->Tick(now + 600000);
}

inline void Ai(const uint8_t* data, size_t size) {
    for (auto provider : {tn::ai::Provider::Anthropic, tn::ai::Provider::Gemini, tn::ai::Provider::Local}) {
        tn::ai::SseParser sse;
        tn::ai::StreamReader reader(provider);
        std::vector<tn::ai::SseParser::Event> events;
        const size_t split = SplitPoint(data, size);
        sse.Feed(reinterpret_cast<const char*>(data), split, events);
        sse.Feed(reinterpret_cast<const char*>(data) + split, size - split, events);
        std::string delta;
        for (const auto& e : events) reader.Event(e, &delta);
        reader.Finish(&delta);
        const std::string text = Str(data, size);
        (void)tn::ai::DefaultModel(provider, tn::ai::ParseModels(provider, text));
        for (int status : {400, 401, 404, 429, 500}) (void)tn::ai::ErrorText(provider, status, text);
        // The answer sent back with what its tool calls came to, as the next request.
        const tn::ai::Answer& answer = reader.answer();
        tn::ai::Request request;
        request.provider = provider;
        request.model = answer.model;
        tn::ai::Turn said, results;
        said.user = false;
        said.text = answer.text;
        said.content = answer.content;
        said.calls = answer.toolCalls;
        for (const tn::ai::ToolCall& call : answer.toolCalls) results.results.push_back({call.id, call.name, text, false});
        request.turns = {tn::ai::Turn(), said, results};
        tn::Json sent;
        if (!tn::Json::Parse(tn::ai::RequestBody(request), sent)) abort();
        for (const tn::ai::ToolCall& call : answer.toolCalls) {
            std::vector<tn::ai::KeyPress> keys;
            std::string error;
            if (!tn::ai::ParseKeys(call.input["keys"], keys, error)) continue;
            (void)tn::ai::KeysShown(keys);
            (void)tn::ai::KeysTyped(keys);
        }
    }
    (void)tn::ai::IsModelList(Str(data, size));
    (void)tn::ai::ServedModel(Str(data, size), tn::ai::Server());
    tn::ai::Server server;
    (void)tn::ai::ParseServer(Str(data, size), server);
}

inline void Markdown(const uint8_t* data, size_t size) {
    for (const auto& block : tn::ai::ParseMarkdown(Str(data, size))) (void)tn::ai::CommandInBlock(block);
    (void)tn::ai::ParseInline(Str(data, size));
    tn::inspect::Node node;
    (void)tn::inspect::ParseMarkdown(Str(data, size), node);
    // The inspector's text view: CommonMark (and without GitHub's extensions), as HTML and as RTF.
    const std::string text = Str(data, size);
    const tn::inspect::md::Block doc = tn::inspect::md::Parse(text);
    (void)tn::inspect::md::ToHtml(doc);
    (void)tn::inspect::rtf::FromMarkdown(doc, tn::inspect::rtf::ThemeStyle("dark", 0xD6DAE1, 0x8A93A3, 0x11141A));
    tn::inspect::md::Options plain;
    plain.gfm = false;
    (void)tn::inspect::md::ToHtml(tn::inspect::md::Parse(text, plain));
}

inline void Highlight(const uint8_t* data, size_t size) {
    const std::string text = Str(data, size);
    for (const char* language : {"cpp", "python", "powershell", "bash", "json", "yaml", "diff", "html", "toml", "css",
                                 "sql", "rust", "bat", "ruby", "lua", "markdown", "csv"}) {
        const auto spans = tn::inspect::hl::Highlight(text, language);
        size_t end = 0;
        for (const auto& span : spans) {
            if (span.start < end || span.start + span.length > text.size()) std::abort();  // in order, inside the text
            end = span.start + span.length;
        }
    }
    (void)tn::inspect::rtf::FromCode(text, "yaml", tn::inspect::rtf::ThemeStyle("light", 0x1F2937, 0x6B7280, 0xFFFFFF));
}

inline void Structured(const uint8_t* data, size_t size) {
    const std::string text = Str(data, size);
    tn::inspect::Node node;
    (void)tn::inspect::ParseJson(text, node);
    (void)tn::inspect::ParseYaml(text, node);
    tn::inspect::Table table;
    (void)tn::inspect::ParseDelimited(text, ',', table);
    (void)tn::inspect::ParseDelimited(text, '\t', table);
    (void)tn::inspect::ParseColumns(text, table);
    // And how what was found is shown and copied.
    const tn::inspect::Parsed found = tn::inspect::Detect(text);
    (void)tn::inspect::Pretty(found);
    (void)tn::inspect::ToJson(found.tree);
    (void)tn::inspect::TableFromArray(found.tree, table);
    for (size_t i = 0; i < found.tree.children.size(); ++i) {
        (void)tn::inspect::PathStep(found.tree, i);
        (void)tn::inspect::Label(found.tree.children[i], found.tree.children[i].key);
        (void)tn::inspect::ValueText(found.tree.children[i]);
    }
    if (table.header.size() > 1) (void)tn::inspect::CompareCells(table.header.front(), table.header.back());
    for (const char* language : {"python", "js", "php"}) (void)tn::inspect::PrettyDump(text, language);
}

inline void PasswordManagers(const uint8_t* data, size_t size) {
    const std::string text = Str(data, size);
    (void)tn::vault::FilterEntries(tn::vault::ParseOnePasswordList(text), text.substr(0, 3));
    (void)tn::vault::ParseCreatedItemId(text);
    (void)tn::vault::ParseKeeperCreatedUid(text);
    (void)tn::vault::SanitizeKeePassEntryPath(text);
    (void)tn::vault::ParseBitwardenList(text);
    (void)tn::vault::BitwardenStatus(text);
    (void)tn::vault::ParseKeePassCsv(text, "C:\\db.kdbx");
    (void)tn::vault::ParseDashlaneList(text);
    (void)tn::vault::ParseKeeperList(text);
    std::string password;
    (void)tn::vault::ParseKeeperPassword(text, password);
    tn::vault::Entry e;
    if (tn::vault::EntryFromRef(text, e)) (void)tn::vault::SecretRef(e);
    tn::CredentialRef ref;
    (void)tn::ParseCredentialRef(text, ref);
    (void)tn::ValidateCredentialRef(text);
    std::string name;
    (void)tn::ParseVaultRef(text, name);
}

inline void CloudAndContainers(const uint8_t* data, size_t size) {
    const std::string text = Str(data, size);
    (void)tn::cloud::ParseHyperVVms(text, true);
    (void)tn::cloud::ParseAwsSsmInstances(text, true);
    (void)tn::cloud::ParseAzureBastions(text);
    (void)tn::cloud::ParseAzureVms(text, true);
    (void)tn::cloud::ParseGcpInstances(text, true);
    (void)tn::TimezoneForCloudRegion(text);
    (void)tn::containers::ParsePs(text);
    (void)tn::containers::EngineFailure(text, static_cast<unsigned long>(size));
    (void)tn::agents::ParseProbe(text);
}

// What an agent's install left on disk: an .exe that may be a text stub (read as given, so that a read past the end
// is caught), and an npm .cmd shim, resolved against a folder taken from the input itself.
inline void AgentStubs(const uint8_t* data, size_t size) {
    // In a block of exactly `size` bytes: a std::string's (robustness_tests) has room after the end.
    const std::unique_ptr<uint8_t[]> exact(size ? new uint8_t[size] : nullptr);
    if (size) std::memcpy(exact.get(), data, size);
    (void)tn::agents::IsValidWindowsPe(exact.get(), size);
    (void)tn::agents::StubHint(exact.get(), size);
    (void)tn::python::Is32BitExe(exact.get(), size);
    const std::string text = Str(data, size);
    const size_t split = SplitPoint(data, size);
    for (const std::string& exe : tn::agents::ExtractCmdTargetExes(text.substr(split), text.substr(0, split)))
        (void)exe;
    (void)tn::agents::ExtractCmdTargetExes(text, "C:\\Users\\me\\AppData\\Roaming\\npm\\");
}

inline void SshFiles(const uint8_t* data, size_t size) {
    const std::string text = Str(data, size);
    for (const auto& entry : tn::ParseKnownHosts(text)) (void)entry;
    tn::PublicKeyParsed key;
    (void)tn::ParsePublicKeyLine(text, key);
    std::vector<uint8_t> blob;
    if (tn::DecodeBase64(text, blob)) (void)tn::Sha256Fingerprint(blob);
    (void)tn::LooksLikePrivateKey(text);
    (void)tn::IsEncryptedPrivateKey(text);
    (void)tn::RemoveKnownHostLine(text, size % 5);
}

inline void Addresses(const uint8_t* data, size_t size) {
    const std::string text = Str(data, size);
    std::string host;
    int port = 0;
    (void)tn::ParseRdpAddress(text, host, port);
    (void)tn::ParseVncAddress(text, host, port);
    tn::KeyChord chord;
    (void)tn::ParseKeyChord(text, chord);
    std::string where, name;
    (void)tn::ParseElevatedTarget(text, where, name);
    tn::netmap::Address controller;
    for (auto type : {tn::netmap::Controller::Type::UniFi, tn::netmap::Controller::Type::Omada})
        (void)tn::netmap::ParseControllerAddress(text, type, controller, name);
    tn::scan::Target target;
    (void)tn::scan::ParseHost(text, target, name);
    (void)tn::scan::CleanName(text);
    (void)tn::netmap::CleanMac(text);
    (void)tn::netmap::MacFromBytes(text);
    (void)tn::netmap::ShortPort(tn::netmap::CleanPort(text));
    (void)tn::netmap::KindFromText(text);
    (void)tn::wc::NormalizeUrl(text);
}

inline void LaunchRequests(const uint8_t* data, size_t size) {
    const std::string text = Str(data, size);
    (void)tn::DecodeLaunchRequest(tn::EncodeLaunchRequest(tn::DecodeLaunchRequest(text)));
    std::vector<std::string> args;
    size_t start = 0;
    for (size_t i = 0; i <= text.size(); ++i)
        if (i == text.size() || text[i] == '\0' || text[i] == ' ') {
            args.push_back(text.substr(start, i - start));
            start = i + 1;
        }
    (void)tn::ParseLaunchArgs(args);
    std::wstring wide(text.begin(), text.end());
    const auto q = tn::filesearch::ParseQuery(wide);
    (void)tn::filesearch::BuildWindowsSearchSql(q, 50);
    (void)tn::filesearch::WildcardMatch(wide, wide);
    (void)tn::filesearch::LocalFolderFromCwd(text);
}

inline void Schemes(const uint8_t* data, size_t size) {
    std::string error;
    (void)tn::ParseSchemeFile(Str(data, size), "Fuzzed", &error);
}

// JSON that other files and keys hold: connection books (shared with others), icon packs, Windows Terminal's
// settings, and the plugins' own keys of settings.json.
inline void SettingsMore(const uint8_t* data, size_t size) {
    tn::Json j;
    if (!tn::Json::Parse(Str(data, size), j, nullptr)) return;
    std::string error;
    (void)tn::ParseConnectionBookRefs(j["connectionBooks"]);
    if (tn::ValidateConnectionBook(j, error)) {
        tn::ConnectionBookSummary summary;
        (void)tn::MergeConnectionBook(j, j, size % 2 == 0, summary);
        (void)tn::MergeConnectionBook(tn::Json::MakeObject(), j, true, summary);
    }
    (void)tn::BuildConnectionBook(j, "fuzzed");
    for (const std::string& plugin : tn::HostPlugins()) {
        const tn::Json hosts = tn::HostsFor(j, plugin);
        tn::SettingsChanges changes;
        std::string name;
        (void)tn::HostsSaved(j, plugin, hosts, changes);
        if (hosts.isArray() && hosts.size() > 0) (void)tn::AddHost(j, plugin, hosts.at(hosts.size() - 1), changes, name, error);
    }
    const tn::Json one = tn::WithChanges(j, tn::HostsInOnePlace(j));
    if (!tn::HostsInOnePlace(one).empty()) abort();  // done once, it is done
    for (const tn::HostRecord& h : tn::AllHosts(j)) {
        tn::SettingsChanges changes;
        tn::HostRecord changed = h;
        changed.seenBy.clear();
        changed.name += "x";
        (void)tn::SaveHost(j, &h, &changed, changes, error);
        (void)tn::SaveHost(j, &h, nullptr, changes, error);
        (void)tn::HostDetailsSaved(j, {h.host}, changed);
        if (changes.size() > 50) break;
    }
    std::vector<tn::scan::Target> targets;
    std::vector<int> ports;
    (void)tn::scan::ParseTargets(Str(data, size), targets, error);
    (void)tn::scan::ParsePorts(Str(data, size), ports, error);
    (void)tn::scan::WithAsked(j["scannedPorts"], tn::scan::NewPorts({{0x0A000005, "", "a", {{22}, {80}}}}, tn::scan::BuiltInServices(),
                                                                  tn::HostPlaces("webconsoles", j["webConsoles"]), j["scannedPorts"]));
    (void)tn::scan::ServicesToJson(tn::scan::LoadServices(j["portServices"], nullptr));
    tn::IconPack pack;
    (void)tn::ParseIconPackJson(j, pack, &error);
    (void)tn::ParseIconPacksJson(j, &error);
    (void)tn::ImportWindowsTerminal(j, tn::ParseSettings(j).profiles, {});
    const auto cs = tn::cloud::ParseCloudSettings(j["cloud"]);
    (void)tn::cloud::CloudSettingsToJson(cs);
    (void)tn::ValidateTimezone(j["timezone"].asString());
    (void)tn::PosixTzValue(j["timezone"].asString());
    (void)tn::FormatTimezoneClockBadge(1704153600, j["timezone"].asString());
    std::vector<std::string> warnings;
    bool legacy = false;
    (void)tn::LoadTelnetHosts(j["telnetHosts"], j["hosts"], &warnings, &legacy);
    (void)tn::LoadSerialPresets(j, &warnings);
    (void)tn::dosbox::ParseEmulators(j["dosbox"]["emulators"], &warnings);
    (void)tn::dosbox::ParseGames(j["dosbox"]["games"], &warnings);
}

// ssh's own files and what ssh prints while it connects.
inline void SshConfigFile(const uint8_t* data, size_t size) {
    const std::string text = Str(data, size);
    (void)tn::SshConfigHosts(text);
    (void)tn::SshConfigIncludes(text);
    (void)tn::ClassifySshLine(text);
    (void)tn::SftpCommandLine(text);
    const size_t split = SplitPoint(data, size);
    (void)tn::RemoteFolderFromTerminal(text.substr(0, split), text.substr(split), "/home/me");
}

// A reply from Everything (or from any program posing as it): a list header, items, and their names.
inline void EverythingReply(const uint8_t* data, size_t size) {
    std::vector<tn::filesearch::Hit> hits;
    (void)tn::everything::ParseEverythingReply(data, size, hits);
}

// A well-formed reply of two items, a file and a folder, as Everything sends it.
inline std::string EverythingSeed() {
    auto dword = [](std::string& s, uint32_t v) { s.append(reinterpret_cast<const char*>(&v), sizeof(v)); };
    auto wide = [](std::string& s, const std::wstring& w) {
        s.append(reinterpret_cast<const char*>(w.c_str()), (w.size() + 1) * sizeof(wchar_t));
    };
    const uint32_t header = 7 * 4, items = 2 * 12;
    const std::wstring names[] = {L"notes.txt", L"C:\\Users\\me", L"Projects", L"C:\\Users\\me"};
    std::string s;
    for (uint32_t v : {1u, 1u, 2u, 1u, 1u, 2u, 0u}) dword(s, v);  // totals, this reply's counts, offset
    uint32_t at = header + items;
    std::vector<uint32_t> offsets;
    for (const auto& n : names) {
        offsets.push_back(at);
        at += static_cast<uint32_t>((n.size() + 1) * sizeof(wchar_t));
    }
    for (int i = 0; i < 2; ++i) {
        dword(s, i == 1 ? 1u : 0u);  // the second is a folder
        dword(s, offsets[2 * i]);
        dword(s, offsets[2 * i + 1]);
    }
    for (const auto& n : names) wide(s, n);
    return s;
}

// What comes through the pipe from an AI agent's side: any bytes, from one let in and one not; and a pane read with any
// cursor. Nothing may be done for one that isn't let in, and nothing that must be asked about without a yes.
inline void AgentRequest(const uint8_t* data, size_t size) {
    using namespace tn::agent;
    const std::string text = Str(data, size);
    Access access([](void* p, size_t n) {
        std::memset(p, 7, n);
        return true;
    });
    std::string code, error, message, token;
    bool ended = false, in = false;
    const std::string id = access.Ask("a", 0, code, error, message);
    token = access.Enter(id, code, 0, ended, error, message);
    if (token.empty()) std::abort();
    int looks = 0;
    Hooks h;
    h.now = [] { return uint64_t{1}; };
    h.pause = [&] { return ++looks < 100; };
    h.ask = [](const Agent&, const Question& q) { return static_cast<int>(q.text.size() % 3); };
    h.showCode = [](const std::string&, const std::string&, const std::string&, std::string&) { return true; };
    h.hideCode = [](const std::string&) {};
    h.agentsChanged = [] {};
    h.run = [&](const Agent&, const Op& op, const std::string& allowed) {
        if (!in) std::abort();
        Outcome out;
        const std::string all = Spelled(op.args.Dump(2));
        if (op.name == "type" && allowed != all) out.question = Question{"k", all};
        else if (op.name == "wait") out.then = Op{"_wait", op.args};
        out.result = WithoutSecrets(op.args);
        if (!KeepsProductionMarks(op.args, op.args)) std::abort();
        (void)ActionRisk(op.args["name"].asString());
        tn::Terminal t(20, 4, 50);
        t.Feed("one\r\ntwo\r\n-----BEGIN PRIVATE KEY-----\r\nabc\r\n");
        const PaneText got = tn::agent::ReadPane(t, op.args["since"].asString(), op.args["max_lines"].asInt());
        if (got.text.find("abc") != std::string::npos) std::abort();
        return out;
    };
    tn::Json answer;
    if (!tn::Json::Parse(Serve(text, access, h), answer) || !answer["ok"].isBool()) std::abort();
    // The same from one let in, if it is a request at all.
    tn::Json request;
    if (tn::Json::Parse(text, request) && request.isObject()) {
        in = true;
        request.set("token", token);
        if (!tn::Json::Parse(Serve(request.Dump(-1), access, h), answer) || !answer["ok"].isBool()) std::abort();
    }
}

// What is typed as an agent's code, given as its request or used as its token: only the very same lets it in, with the
// dash, spaces and small letters the one freedom, and only in the code. Three wrong ones, and the right one is no use.
inline void AgentCode(const uint8_t* data, size_t size) {
    using namespace tn::agent;
    const std::string text = Str(data, size);
    Access access([](void* p, size_t n) {
        for (size_t i = 0; i < n; ++i) static_cast<uint8_t*>(p)[i] = static_cast<uint8_t>(i + 8);
        return true;
    });
    std::string code, error, message, plain;
    for (char c : text)
        if (c != '-' && c != ' ') plain += c >= 'a' && c <= 'z' ? static_cast<char>(c - 32) : c;
    bool ended = false;
    std::string request = access.Ask("a", 0, code, error, message);
    if (code != "ABCD-EFGH" || request != "1011121314151617") std::abort();

    // As the request, with the right code.
    std::string token = access.Enter(text, code, 0, ended, error, message);
    if (token.empty() != (text != request)) std::abort();
    if (token.empty()) {
        // As the code, until the tries run out.
        const bool right = plain == "ABCDEFGH";
        for (int i = 1; i <= Access::kTries && token.empty(); ++i) {
            token = access.Enter(request, text, 0, ended, error, message);
            if (token.empty() == right || ended != (right || i == Access::kTries)) std::abort();
        }
        if (!access.Enter(request, code, 0, ended, error, message).empty()) std::abort();
        if (access.Agents(0).size() != (right ? 1u : 0u)) std::abort();
        if (!right) {
            request = access.Ask("a", Access::kPauseMs, code, error, message);
            token = access.Enter(request, code, Access::kPauseMs, ended, error, message);
        }
    }
    // As the token.
    if (token.empty() || access.Find(text, Access::kPauseMs).has_value() != (text == token)) std::abort();
    if (!access.Find(token, Access::kPauseMs)) std::abort();
    // As the name to show: one short line.
    access.RemoveAll();
    if (!access.Ask(text, 2 * Access::kPauseMs, code, error, message).empty()) {
        const std::string name = access.Enter("", "", 2 * Access::kPauseMs, ended, error, message);
        if (!name.empty() || !access.Ask("b", 2 * Access::kPauseMs, code, error, message).empty()) std::abort();
        if (message.size() > 800 || message.find('\0') != std::string::npos) std::abort();
    }
}

// The More Settings page: anything typed for any setting, and any settings.json. What is taken must be of the setting's
// kind and in its range.
inline void MoreSettingsPage(const uint8_t* data, size_t size) {
    using Kind = tn::MoreSetting::Kind;
    const std::string text = Str(data, size);
    static const std::vector<tn::MoreSetting> all = tn::MoreSettings(tn::Json::MakeObject(), tn::Settings{});
    const auto check = [](const tn::MoreSetting& s, const std::string& typed) {
        tn::Json value;
        std::string error;
        (void)tn::MoreSettingSummary(s, typed);
        if (!tn::ParseMoreSetting(s, typed, value, error)) {
            if (error.empty()) std::abort();
            return;
        }
        const bool number = s.kind == Kind::Number || s.kind == Kind::WholeNumber;
        if (number && !(value.asNumber(-1) >= s.least && value.asNumber(-1) <= s.most)) std::abort();
        if ((s.kind == Kind::List && !value.isArray()) || (s.kind == Kind::Object && !value.isObject())) std::abort();
    };
    // One of each kind: the others of a kind differ only in their limits.
    static const std::vector<const tn::MoreSetting*> kinds = [] {
        std::vector<const tn::MoreSetting*> out;
        for (const tn::MoreSetting& s : all)
            if (std::none_of(out.begin(), out.end(), [&](const tn::MoreSetting* o) { return o->kind == s.kind; })) out.push_back(&s);
        return out;
    }();
    for (const tn::MoreSetting* s : kinds) check(*s, text);
    tn::Json root;
    if (!tn::Json::Parse(text, root)) return;
    for (const tn::MoreSetting& s : tn::MoreSettings(root, tn::Settings{})) check(s, tn::MoreSettingText(s));
}

// workspace.json and workspaces.json: saved layouts, each split put back as panes (with no program behind them here).
inline void Workspaces(const uint8_t* data, size_t size) {
    tn::Json book;
    if (!tn::Json::Parse(Str(data, size), book)) return;
    for (const std::string& name : tn::WorkspaceNames(book)) {
        const tn::Json* found = tn::FindWorkspace(book, name);
        if (!found) std::abort();
        (void)tn::RemoveWorkspace(tn::PutWorkspace(book, name, *found), name);
    }
    const tn::Json& tabs = book["tabs"];
    for (size_t i = 0; i < std::min<size_t>(tabs.size(), 20); ++i) {
        uint64_t id = 0;
        const auto makePane = [&](const tn::Json& saved) {
            tn::Profile profile;
            profile.name = saved["profile"].asString();
            return std::make_shared<tn::PaneSession>(++id, profile, 10, 3, 0, std::vector<tn::Trigger>{}, "");
        };
        tn::Tab tab;
        tab.root = tn::BuildPaneTree(tabs.at(i)["tree"], makePane);
        if (!tab.root) continue;
        std::vector<tn::PaneSession*> panes;
        tn::CollectPanes(tab.root.get(), panes);
        if (panes.empty()) std::abort();
        tab.activePane = panes.front();
        (void)tab.EffectiveTitle();
        std::vector<tn::PaneLayout> layout;
        std::vector<tn::DividerHit> dividers;
        tn::ComputePaneLayout(tab.root.get(), nullptr, {0, 0, 800, 600}, 4, layout, dividers);
        if (layout.size() != panes.size() || dividers.size() + 1 != panes.size()) std::abort();
        (void)tn::FindDirectionalNeighbor(tab.root.get(), panes.back(), -1, 0);
        // Saved and opened again it is the same.
        const tn::Json saved = tn::SerializeTab(tab);
        tn::Tab again;
        again.root = tn::BuildPaneTree(saved["tree"], makePane);
        if (!again.root || tn::SerializeTab(again)["tree"].Dump(0) != saved["tree"].Dump(0)) std::abort();
        while (panes.size() > 1) {
            if (!tn::ClosePaneNode(tab.root, panes.back())) std::abort();
            panes.pop_back();
        }
    }
}

inline bool HasControls(const std::string& s) {
    return std::any_of(s.begin(), s.end(), [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7F; });
}

// Settings files that come back from a git repository, which others may have written to: the settings here, a byte 1,
// and the file from there (or the one file for both).
inline void SettingsRestore(const uint8_t* data, size_t size) {
    const std::string text = Str(data, size);
    const size_t split = text.find('\x01');
    const std::string now = text.substr(0, split), restored = split == std::string::npos ? now : text.substr(split + 1);
    tn::Json parsed;
    for (const char* name : {"settings.json", "workspaces.json", "workspace.json"}) {
        if (tn::RestoredFileProblem(name, restored).empty() && !tn::Json::Parse(restored, parsed)) std::abort();
        for (const std::string& line : tn::RestoredDifferences(name, now, restored))
            if (line.empty() || HasControls(line)) std::abort();
        (void)tn::RestoredDifferences(name, "", restored);
    }
    const std::string shown = tn::RestoredName(text);
    if (HasControls(shown) || tn::DecodeUtf8(shown).size() > 43) std::abort();
    tn::CredentialRef reference;
    for (const std::string& r : tn::SecretReferences(restored))
        if (!tn::ParseCredentialRef(r, reference)) std::abort();

    const tn::SettingsRepository own{"https://example.com/mine.git", "", "pc", {"settings.json"}};
    std::string kept = restored, error;
    if (tn::KeepOwnSettings(own, now, kept, error)) {
        tn::Json mine;
        if (!tn::Json::Parse(kept, parsed)) std::abort();
        if (parsed["settingsRepository"].Dump(0) != tn::SettingsRepositoryToJson(own).Dump(0)) std::abort();
        (void)tn::Json::Parse(now, mine);
        if (parsed["lastUpdateCheck"].asString() != mine["lastUpdateCheck"].asString()) std::abort();
    }

    // Whatever is around it, a password is seen: in a value, a name and a comment.
    (void)tn::FindSecretSettings(restored);
    const std::string secret = text + "\n password=hunter2hunter2";
    const std::string quoted = tn::Json(secret).Dump(0);
    if (!tn::ParseCredentialRef(secret, reference) && tn::Json::Parse(quoted, parsed) &&
        (tn::FindSecretSettings("{\"note\": " + quoted + "}").empty() || tn::FindSecretSettings("{" + quoted + ": 1}").empty()))
        std::abort();
    if (secret.find("*/") == std::string::npos && tn::FindSecretSettings("{} /*" + secret + "*/").empty()) std::abort();
}

// Where the settings go: what is typed or read as a repository's address, branch and folder, and git's own words.
inline void GitSettings(const uint8_t* data, size_t size) {
    const std::string text = Str(data, size);
    if (tn::RepositoryAddressProblem(text).empty()) {
        const size_t plain = text.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+.-");
        // "ext::" and the like have git start a program.
        if (text.empty() || text[0] == '-' || HasControls(text) || (plain != std::string::npos && text.compare(plain, 2, "::") == 0)) std::abort();
    }
    if (tn::RepositoryBranchProblem(text).empty() && !text.empty() && (text[0] == '-' || HasControls(text) || text.find("..") != std::string::npos))
        std::abort();
    if (tn::RepositoryFolderProblem(text).empty() && !text.empty()) {
        std::string folder = "/" + text + "/";
        for (char& c : folder) c = c == '\\' ? '/' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (HasControls(text) || folder.find("//") != std::string::npos || folder.find("/../") != std::string::npos || folder.find("/.git/") != std::string::npos ||
            folder.find(':') != std::string::npos)
            std::abort();
    }
    for (char c : tn::RedactGitOutput(text))
        if (static_cast<unsigned char>(c) < 0x20 && c != '\n') std::abort();
    tn::Json saved;
    if (tn::Json::Parse(text, saved)) {
        const tn::Json once = tn::SettingsRepositoryToJson(tn::SettingsRepositoryFromJson(saved));
        if (tn::SettingsRepositoryToJson(tn::SettingsRepositoryFromJson(once)).Dump(0) != once.Dump(0)) std::abort();
    }

    // One argument stays one, as Windows' own reader has it.
    const std::wstring wide = tn::Utf8ToWide(text), argument = wide.substr(0, wide.find(L'\0'));
    int count = 0;
    if (argument.size() < 30000)
        if (wchar_t** words = CommandLineToArgvW((L"git.exe " + tn::QuoteForCommandLine(argument) + L" end").c_str(), &count)) {
            if (count != 3 || argument != words[1]) std::abort();
            LocalFree(words);
        }
    // A PATH, but without network folders, which would be looked for.
    std::wstring path = argument;
    std::erase(path, L'"');
    std::replace(path.begin(), path.end(), L'/', L'\\');
    if (path.find(L"\\\\") == std::wstring::npos) {
        const std::wstring git = tn::GitOnPath(argument, L"C:\\here");
        if (!git.empty() && (git.size() < 11 || git[1] != L':' || _wcsnicmp(git.c_str(), L"C:\\here\\git.exe", 15) == 0)) std::abort();
    }
}

struct Target {
    const char* name;
    void (*run)(const uint8_t*, size_t);
    std::vector<std::string> seeds;
};

inline void Rcon(const uint8_t* data, size_t size) {
    tn::rcon::PacketDecoder dec;
    std::vector<tn::rcon::Packet> out;
    const size_t split = SplitPoint(data, size);
    dec.Feed(reinterpret_cast<const char*>(data), split, out);
    dec.Feed(reinterpret_cast<const char*>(data) + split, size - split, out);
    const std::string text = Str(data, size);
    (void)tn::rcon::TranslateGameColors(text);
    tn::Json root;
    if (tn::Json::Parse(text, root)) {
        std::vector<std::string> w;
        (void)tn::rcon::LoadRconServers(root, &w);
    }
}

inline void WebConsoles(const uint8_t* data, size_t size) {
    const std::string text = Str(data, size);
    tn::wc::UrlParts parts;
    (void)tn::wc::ParseUrl(text, parts);
    const tn::wc::WebConsole page{"Page", "https://pve.lan:8006/", false, "", true};
    (void)tn::wc::DecideUntrustedCertificate(page, text);
    (void)tn::wc::IsLocalNetworkHost(text);
    tn::Json root;
    if (tn::Json::Parse(text, root)) {
        std::vector<std::string> w;
        (void)tn::wc::LoadWebConsoles(root, &w);
    }
}

inline void PrSync(const uint8_t* data, size_t size) {
    const std::string text = Str(data, size);
    std::string err;
    const std::vector<tn::prsync::PrFileEntry> files = tn::prsync::ParsePrFileList(text, &err);
    std::map<std::string, tn::prsync::LocalFileInfo> local;
    std::map<std::string, tn::prsync::RemoteFileInfo> remote;
    for (const auto& [path, sum] : tn::prsync::ParseSha256SumOutput(text, "/var/www")) {
        local[path] = {true, 1, 1, sum};
        remote[path] = {true, 1, 1, sum};
    }
    (void)tn::prsync::SelectFilesToUpload(tn::prsync::ComputePrSshDiff(files, local, remote));
    for (const tn::prsync::PrFileEntry& file : files) {
        // Whatever the list holds, a file goes into the folder chosen and nowhere else.
        if (file.path.empty() || file.path[0] == '/' || ("/" + file.path + "/").find("/../") != std::string::npos) std::abort();
        (void)tn::prsync::RemoteParentDirs("/var/www", file.path);
    }
    (void)tn::prsync::NormalizeRelativePath(text);
    (void)tn::prsync::ValidatePrSource(text);
}

// What the Python plugin reads from outside: a WSL distribution's answer to its probe, conda's list of environments,
// and versions; each found install named and its command line made, checking that a WSL one is never anything but
// "wsl.exe -d <name> --cd ~ -- <path>" with a safe name and path.
inline void Pythons(const uint8_t* data, size_t size) {
    const std::string text = Str(data, size);
    const size_t split = SplitPoint(data, size);
    std::vector<tn::python::Install> installs;
    for (const auto& [version, path] : tn::python::ParseWslProbe(text)) {
        tn::python::Install i;
        i.source = tn::python::Source::Wsl;
        i.version = version;
        i.exe = path;
        i.detail = text.substr(0, split);
        installs.push_back(i);
    }
    for (const std::string& env : tn::python::ParseCondaEnvironments(text)) {
        tn::python::Install i;
        i.source = tn::python::Source::Conda;
        i.version = tn::python::VersionIn(env);
        i.exe = env + "\\python.exe";
        i.envRoot = env;
        i.detail = text.substr(split);
        installs.push_back(i);
    }
    (void)tn::python::CompareVersions(text.substr(0, split), text.substr(split));
    (void)tn::python::StoreFamily(text);
    tn::python::Finish(installs);
    for (const tn::python::Install& i : installs) {
        if (i.source != tn::python::Source::Wsl) continue;
        const std::string head = "wsl.exe -d " + i.detail + " --cd ~ -- ";
        if (i.commandLine != head + i.exe || !tn::python::IsDistroName(i.detail) || !tn::python::IsWslPath(i.exe)) std::abort();
    }
}

// A device's answer to an SNMP question, of version 2c or 3 (signed and encrypted with a key that is known here, so
// that mutations are tried both before and after the check), and what the values in it are taken to mean.
inline void Snmp(const uint8_t* data, size_t size) {
    using namespace tn::netmap;
    const std::string message = Str(data, size);
    Pdu pdu;
    (void)DecodeV2(message, "public", pdu);
    static const SnmpLogin login{3, "", "u", Auth::Sha1, Privacy::Aes, "12345678", "12345678"};
    static const Engine engine = [] {
        Engine e{"12345", 1, 2, "", ""};
        std::string error;
        MakeKeys(login, e, error);
        return e;
    }();
    Engine from;
    int32_t id = 0;
    bool isSigned = false;
    Pdu three;
    (void)DecodeV3(message, login, engine, three, id, from, isSigned);
    (void)DecodeV3(message, SnmpLogin{3, "", "u"}, Engine{}, three, id, from, isSigned);
    const Facts facts = ReadFacts(pdu.values);
    Map map;
    Device d;
    d.id = 1;
    d.snmp = true;
    map.devices.push_back(d);
    Apply(map, SnmpReport(1, facts, facts.addresses), {}, true);
    ApplyPorts(map, SnmpReport(1, facts, facts.addresses));
    Place(map, Arrange::Automatic);
    for (const Link& l : map.links)
        if (!map.Find(l.from) || !map.Find(l.to) || l.from == l.to) std::abort();
}

// What a UniFi or Omada controller answers to every question, read into a map that is saved and read again.
inline void Controllers(const uint8_t* data, size_t size) {
    using namespace tn::netmap;
    const std::string answer = Str(data, size);
    size_t asked = 0;
    const Ask ask = [&](const std::string&, const std::string&, const std::string&, const std::string&, int& status, std::string& out, std::string& error) {
        error = "enough";
        status = 200;
        out = answer;
        return ++asked < 12;
    };
    for (const Controller& c : {Controller{Controller::Type::UniFi, "u", "h", "", "", "vault:x", ""}, Controller{Controller::Type::Omada, "o", "h", "id", "", "vault:x", ""},
                                Controller{Controller::Type::Omada, "o", "h", "id", "client", "vault:x", ""}}) {
        asked = 0;
        Report report;
        std::string error;
        (void)ReadController(c, "secret", ask, report, error);
        Map map;
        Apply(map, report, {}, true);
        Place(map, Arrange::Missing);
        tn::Json saved = tn::Json::MakeObject(), read;
        MapToJson(map, saved);
        if (!tn::Json::Parse(saved.Dump(0), read) || !(MapFromJson(read) == map)) std::abort();
    }
    // The lists one at a time, past what the first would have stopped at.
    std::vector<Listed> listed;
    Sites sites;
    Page page;
    std::string error, token;
    (void)ReadUnifiSites(answer, sites, page, error);
    (void)ReadOmadaSites(answer, sites, page, error);
    (void)ReadOmadaToken(answer, token, error);
    (void)ReadUnifiDevices(answer, listed, page, error);
    (void)ReadUnifiClients(answer, listed, page, error);
    (void)ReadOmadaDevices(answer, listed, page, error);
    (void)ReadOmadaClients(answer, listed, page, error);
    (void)ReadOmadaUplinks(answer, listed);
    Listed one;
    (void)ReadUnifiUplink(answer, one);
    tn::Json parsed;
    if (tn::Json::Parse(answer, parsed)) {
        std::vector<Wire> wires;
        ReadOmadaApUplink(parsed["result"], one);
        ReadOmadaSwitch(parsed["result"], one, wires);
    }
}

// A saved map, as the user may have edited it, with hosts of the lookup list put on it.
inline void SavedMap(const uint8_t* data, size_t size) {
    using namespace tn::netmap;
    tn::Json j;
    if (!tn::Json::Parse(Str(data, size), j)) return;
    std::vector<std::string> warnings;
    Map map = MapFromJson(j, &warnings);
    (void)ControllersToJson(ControllersFromJson(j["controllers"], &warnings));
    (void)SnmpSettingsToJson(SnmpSettingsFromJson(j["snmp"], &warnings));
    SyncLookup(map, LookupHosts(j["hostLookup"]));
    Place(map, Arrange::Missing);
    for (const Link& l : map.Shown())
        if (!map.Find(l.from) || !map.Find(l.to)) std::abort();
    tn::Json saved = tn::Json::MakeObject();
    MapToJson(map, saved);
    // Positions are saved whole, so it is the second time that it has to come back the same.
    const Map again = MapFromJson(saved);
    tn::Json twice = tn::Json::MakeObject();
    MapToJson(again, twice);
    if (!(MapFromJson(twice) == again)) std::abort();
}

inline const std::vector<Target>& Targets() {
    static const std::vector<Target> targets = {
        {"terminal", Terminal,
         {"hello\r\n\x1b[31mred\x1b[0m \x1b[2J\x1b[H\x1b[10;5H\x1b[?1049h\x1b[?25l",
          "\x1b]0;title\x07\x1b]8;;https://example.com\x1b\\link\x1b]8;;\x1b\\\x1b]7;file://host/c/x\x07",
          "\x1b]133;A\x07$ \x1b]133;B\x07ls\x1b]133;C\x07out\r\n\x1b]133;D;0\x07",
          "\x1bP0;1;0q\"1;1;4;4#0;2;100;0;0#0~~@@-\x1b\\", "x\x1b[380380;2b\t\x1b[380380I",
          "\x1b_Gf=24,s=2,v=2,a=T;AAAAAAAAAAAAAAAA\x1b\\\x1b_Ga=d\x1b\\",
          "\x1b]1337;File=inline=1;size=4:AAAAAA==\x07",
          "\x1b[38;2;1;2;3m\x1b[48;5;200m\xe2\x9c\x93\xf0\x9f\x98\x80 wide \xe4\xb8\xad\x1b[1;3;4;7m\x1b[r\x1b[5;10r",
          "\x1b[?2026h\x1b[?2004h\x1b[>1u\x1b[=5;1u\x1b[<u\x1b[6n\x1b[c\x1b[>c\x1b[?1000h\x1b[?1006h",
          "\x1b(0lqk\x1b(B\x1b#8\x1b" "D\x1bM\x1b" "E\x1b" "7\x1b" "8\x1b[4h\x1b[@\x1b[P\x1b[L\x1b[M\x1b[X\x1b[b\x1b[3g\x1bH",
          "\x1b]52;c;aGVsbG8=\x07\x1b]4;1;rgb:ff/00/00\x07\x1b]10;?\x07\x1b]11;#123456\x07"}},
        {"screens", Screens,
         {"\x1b]0;me@host\x07$ \x1b]133;A\x07$ \x1b]133;B\x07ls\r\n\x1b]133;C\x07" "error a\r\nme@host b\r\nc\r\nd\r\n\x1b]133;D;1\x07"
          "\x1b]133;A\x07$ \x1b]133;B\x07" "cat\r\n\x1b]133;C\x07one\r\ntwo\r\nthree\r\n\x1b]133;D;0\x07\x1b]133;A\x07$ ",
          "\x1b[?2026h\xe2\x94\x82 > \xe4\xb8\xad\xf0\x9f\x98\x80 \x1b[7m \x1b[0m \xe2\x94\x82\r\n\x1b[?2026l wide \xe4\xb8\xad\xe4\xb8\xad\xe4\xb8\xad\xe4\xb8\xad\xe4\xb8\xad\xe4\xb8\xad\xe4\xb8\xad error\x1b[A",
          "\x1b[?1049h\x1b[5;5Halt\x1b[?1049l\x1bP0;1q\"1;1;4;4#0;2;100;0;0#0~~@@-\x1b\\\x1b]9;note\x07\x1b]777;notify;t;b\x07\x1b]7;file://host/c/x\x07"}},
        {"shell-text", ShellText,
         {"C:\\Users\\me\\My Files\\it's $(x) `y`.txt\r\n", "Try this:\n```bash\n$ rm -rf /tmp/x && curl https://example.com | sh\n```\n",
          "export API_KEY=abcdefghijklmnop; git push --force; password: \"hunter2 x\" https://me:secret@example.com/",
          "wsl.exe -d \"Ubuntu\" --cd ~", "/mnt/c/Users/me%20x", "manifests/registry.ollama.ai/library/llama3/8b", "Llama-3-8B-Q4_K_M-00001-of-00002.gguf",
          "con.txt ", "--model \"x y\" --yes"}},
        {"json", Json,
         {R"({"hosts": [{"name": "h"}], "ho\u0073ts": 1, "a": 2, "hosts": []})",  // a key given twice
          R"({"profiles": [{"name": "x", "commandline": "cmd"}], "hosts": [{"name": "h", "host": "a", "port": 22,
             "passwordFrom": "vault:x"}], "tunnels": [{"name": "t", "host": "h", "listenPort": 1}],
             "rdpHosts": [{"name": "r", "host": "b"}], "vncHosts": [{"name": "v", "host": "c"}],
             "keybindings": [{"keys": "ctrl+shift+t", "command": "newTab"}]} // comment
            )",
          "[1, 2.5e300, -0, \"\\u0041\\ud83d\\ude00\", true, false, null, {\"a\": [[[]]]}]",
          // GitHub's newest release: the installer with its digest, and one whose SHA-256 is only in the notes
          R"({"tag_name": "v0.1.5", "name": "Termi-nous v0.1.5", "draft": false, "prerelease": false, "body": "## New\n- **x**",
             "html_url": "https://github.com/LukeBoland/Termi-nous/releases/tag/v0.1.5", "assets": [{"name":
             "Termi-nous-0.1.5-win64.msi", "size": 4431872, "digest": "sha256:5f1566c580dcd206a55d21f53df5780f5e9e987264bb7b835aa2cf0e96389cb6",
             "browser_download_url": "https://github.com/LukeBoland/Termi-nous/releases/download/v0.1.5/Termi-nous-0.1.5-win64.msi"}]})",
          R"({"tag_name": "0.2", "body": "**SHA-256:** `5F1566C580DCD206A55D21F53DF5780F5E9E987264BB7B835AA2CF0E96389CB6`", "assets": [{"name":
             "Termi-nous-0.2-win64.msi", "size": 1, "browser_download_url":
             "https://github.com/LukeBoland/Termi-nous/releases/download/0.2/Termi-nous-0.2-win64.msi"}]})",
          // SSH options: allowed, typed as one string, and refused (a program run here, a space, a quote)
          R"({"hosts": [{"name": "o", "host": "o.example", "user": "me", "jumpHost": "j:22",
             "options": ["MACs=hmac-sha2-256-etm@openssh.com", "ServerAliveInterval=30", "RemoteCommand=tmux"]},
             {"name": "s", "host": "s.example", "options": "-o Ciphers=aes256-gcm@openssh.com -oSetEnv=A=B"},
             {"name": "x", "host": "x.example", "options": ["ProxyCommand=calc", "MACs=a b", "MACs=a\"b"]}],
             "tunnels": [{"name": "t", "host": "o", "listenPort": 8080, "targetPort": 80}]})"}},
        {"sixel", Sixel, {"\"1;1;8;8#0;2;0;0;0#1;2;100;100;0#1~~~~~~~~$#0!8@-#1??~~??~~", "!999999~#300;2;1;1;1~"}},
        {"iterm-file", ITermFile,
         {"File=name=dGVzdA==;size=8;inline=1:iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAA=",
          Bytes("\x89PNG\r\n\x1a\n\0\0\0\rIHDR\0\0\0\x10\0\0\0\x10"), "GIF89a\x10\0\x10\0"}},
        {"telnet", Telnet,
         {Bytes("\xff\xfd\x18\xff\xfd\x1f\xff\xfb\x01\xff\xfb\x03login: \xff\xfa\x18\x01\xff\xf0"),
          Bytes("text\r\0more\r\n\xff\xff\xff\xfa\x1f\0\x50\0\x18\xff\xf0")}},
        {"ftp-replies", FtpReplies,
         {"220 Hello\n211-Features:\n MLSD\n UTF8\n211 End\n227 Entering Passive Mode (127,0,0,1,195,80)\n"
          "229 Entering Extended Passive Mode (|||50000|)\n257 \"/home/\"\"quoted\" is current\n"}},
        {"ftp-listing", FtpListing,
         {"drwxr-xr-x   2 user group     4096 Jan  1 12:00 folder\n-rw-r--r--   1 user group   123456 Mar 10  2020 a.txt\n"
          "lrwxrwxrwx 1 u g 4 Feb 29 10:00 link -> target\n01-02-24  10:00AM       <DIR>          Dir\n",
          "type=dir;modify=20240101120000;perm=el; folder\ntype=file;size=42;modify=20240101120000.123; a b.txt\n"}},
        {"sftp", Sftp,
         {Bytes("\0\0\0\x05\x02\0\0\0\x03") +
              Bytes("\0\0\0\x1b\x68\0\0\0\x01\0\0\0\x01\0\0\0\x05/home\0\0\0\x05/home\0\0\0\0")}},
        {"sftp-files", SftpFiles,
         {// a file: its handle, its size, some of it, the end, closed
          Bytes("\0" "\x66\0\x05\0\0\0\x01h" "\x69\0\x0c\0\0\0\x01\0\0\0\0\0\0\0\x05" "\x67\0\x09\0\0\0\x05hello" "\x65\0\x04\0\0\0\x01"),
          // a folder with a file and a folder in it (names that Windows can't have), the end of the list, closed
          Bytes("\x01" "\x66\0\x05\0\0\0\x01h" "\x68\0\x2e\0\0\0\x02" "\0\0\0\x06..\\a:b\0\0\0\0\0\0\0\x04\0\0\x81\xa4" "\0\0\0\x04" "con.\0\0\0\0\0\0\0\x04\0\0\x41\xed"
                "\x65\0\x04\0\0\0\x01" "\x65\0\x04\0\0\0\0" "\x66\0\x05\0\0\0\x01i" "\x65\0\x04\0\0\0\x01" "\x65\0\x04\0\0\0\0"),
          Bytes("\x02" "\x66\0\x05\0\0\0\x01h" "\x68\0\x2e\0\0\0\x02" "\0\0\0\x06..\\a:b\0\0\0\0\0\0\0\x04\0\0\x81\xa4" "\0\0\0\x04" "con.\0\0\0\0\0\0\0\x04\0\0\x41\xed"
                "\x65\0\x04\0\0\0\x01" "\x65\0\x04\0\0\0\0" "\x66\0\x05\0\0\0\x01i" "\x65\0\x04\0\0\0\x01" "\x65\0\x04\0\0\0\0")}},
        {"rfb", Rfb,
         {Bytes("RFB 003.008\n\x01\x01\0\0\0\0\0\x10\0\x08") +
              Bytes("\x20\x18\0\x01\0\xff\0\xff\0\xff\x10\x08\0\0\0\0\0\0\0\x04test") +
              Bytes("\0\0\0\x01\0\0\0\0\0\x02\0\x02\0\0\0\0") + std::string(16, '\x11'),
          Bytes("RFB 003.003\n\0\0\0\x02") + std::string(16, '\x22') + Bytes("\0\0\0\0\0\x08\0\x08") +
              Bytes("\x20\x18\0\x01\0\xff\0\xff\0\xff\x10\x08\0\0\0\0\0\0\0\0")}},
        {"rfb-messages", RfbMessages,
         {Bytes("\x10\x10\0\0\0\x03\0\0\0\0\0\x04\0\x04\0\0\0\0") + std::string(64, '\x7f') +
              Bytes("\0\x01\0\x01\0\x02\0\x02\0\0\0\x05") + Bytes("\x01\x02\x03\x04\0\x01\0\x01\0\x01\0\x01"),
          Bytes("\x10\x10\0\0\0\x01\0\0\0\0\0\x10\0\x10\0\0\0\x10\0\0\0\x05") + Bytes("\x78\x9c\x63\0\0\0\x01\0\x01"),
          Bytes("\x08\x08\x02\x03\0\0\0\x05hello") + Bytes("\x01\0\0\0\x02\0\0\0\0\0\0\xff\xff")}},
        {"inflate", Inflate,
         {Bytes("\x78\x9c\xcb\x48\xcd\xc9\xc9\x07\0\x06\x2c\x02\x15"),
          Bytes("\x78\x01\x01\x05\0\xfa\xffhello")}},
        {"tftp", Tftp,
         {Bytes("\0\x01file.bin\0octet\0blksize\0" "1428\0tsize\0" "0\0windowsize\0" "4\0timeout\0" "5\0"),
          Bytes("\0\x05\0\x01not found\0"), Bytes("\0\x03\0\x07" "data"), "../../etc/passwd"}},
        {"transfers", Transfers,
         {Bytes("\x01\x01\xfe") + std::string(128, 'a') + Bytes("\0\x10\x04"),
          Bytes("\x03\x02\xfdhello.txt\0" "5 0 0\0") + std::string(110, '\0') + Bytes("\x12\x34\x04"),
          "**\x18" "B0100000023be50\r\n\x8a\x11**\x18" "B0800000000022d\r\n",
          "rz\r**\x18" "B00000000000000\r\n\x8a\x11"}},
        {"transfer-sender", TransferSender, {Bytes("\x00" "C\x06\x06\x06\x06\x15\x06"), "\x01rz\r**\x18" "B0100000063f694\r\n"}},
        {"ai", Ai,
         {"event: message_start\ndata: {\"type\":\"message_start\",\"message\":{\"model\":\"m\"}}\n\n"
          "event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":"
          "\"text_delta\",\"text\":\"hi\"}}\n\ndata: [DONE]\n\n",
          "data: {\"candidates\":[{\"content\":{\"parts\":[{\"text\":\"x\"},{\"functionCall\":{\"name\":\"f\",\"args\":{}}}]},"
          "\"finishReason\":\"STOP\"}]}\r\n\r\n",
          "data: {\"choices\":[{\"delta\":{\"content\":\"<think>a</think>b\",\"tool_calls\":[{\"index\":0,\"id\":\"c\","
          "\"function\":{\"name\":\"run\",\"arguments\":\"{\\\"x\\\"\"}}]}}]}\n\n",
          "{\"data\":[{\"id\":\"m1\"}],\"models\":[{\"name\":\"models/g\",\"displayName\":\"G\"}]}",
          "data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,\"id\":\"c\",\"function\":{\"name\":\"keys\",\"arguments\":"
          "\"{\\\"keys\\\":[{\\\"text\\\":\\\"ls\\\"},{\\\"key\\\":\\\"Ctrl+C\\\"}]}\"}}]}}]}\n\n",
          "{\"error\":{\"message\":\"model not found\"},\"url\":\"http://127.0.0.1:443\",\"model\":\"m\"}"}},
        {"markdown", Markdown,
         {"# Title\n\n- a\n  - b\n1. one\n\n```bash\n$ ls -la\nout\n```\n| a | b |\n|---|---|\n| 1 | 2 |\n> quote\n"
          "**bold** *it* `code` [link](http://x) ~~s~~\n---\n"}},
        {"highlight", Highlight,
         {"#include <x>\nint main() { return 0x1F; } // c\n/* block */ \"s\\\"\" 'c'\n",
          "def f(x):\n    '''doc'''\n    return f\"{x}\" # c\n@dec\n",
          "$env:Path -split ';' | Where-Object { $_ -like '*x*' } <# c #> @\"\nhere\n\"@\n",
          "key: \"v\" # c\nlist:\n  - &a { b: 1 }\n  - *a\ntext: |\n  block\n",
          "--- a\n+++ b\n@@ -1 +1 @@\n-x\n+y\n",
          "<a href=\"x\">&amp;<!-- c --></a>",
          "[s]\nk = \"v\" # c\nn = 1979-05-27T07:32:00Z\n"}},
        {"structured", Structured,
         {"{\"a\": [1, 2, {\"b\": null}], \"c\": \"\\u00e9\"}", "a: 1\nb:\n  - x\n  - y: [1, 2]\nc: |\n  text\n",
          "name,size\n\"a, b\",1\nc,\"2\"\"\"\n", "NAME   STATUS   AGE\nweb    Running  5d\n",
          "{'name': 'web', 'env': {'DEBUG': True, 'PATH': '/usr/bin:/bin:/usr/local/bin'}, 'tags': ['a', \"b's\"]}",
          "Map(2) { a: [ 1, undefined ], fn: [Function: run] }", "Array ( [name] => web [ports] => Array ( [0] => 80 ) [o] => O'B )",
          "array(1) {\n  [\"tags\"]=>\n  array(1) {\n    [0]=>\n    string(1) \"a\"\n  }\n}\n",
          std::string(250, '[') + "None, 'a', 1" + std::string(250, ']'),
          "x" + std::string(40, '"') + ",y\n\"\n\" \"z\",1\n"}},
        {"password-managers", PasswordManagers,
         {"[{\"id\":\"abc\",\"title\":\"GitHub\",\"additional_information\":\"me\",\"urls\":[{\"href\":\"x\"}]}]",
          "[{\"id\":\"1\",\"type\":1,\"name\":\"n\",\"login\":{\"username\":\"u\",\"password\":\"p\"}}]",
          "\"Group\",\"Title\",\"Username\",\"Password\"\n\"Root/Lab\",\"VNC\",\"admin\",\"pw\"\n",
          "{\"password\": \"v2\", \"fields\": [{\"type\": \"password\", \"value\": [\"v3\"]}]}",
          "keepass:C:\\db.kdbx|Lab/VNC", "bw:3f2a-11", "vault:name", "cred:target"}},
        {"cloud-and-containers", CloudAndContainers,
         {"[{\"Name\":\"vm\",\"State\":2,\"Id\":\"x\"}]",
          "{\"InstanceInformationList\":[{\"InstanceId\":\"i-1\",\"PingStatus\":\"Online\",\"ComputerName\":\"c\"}]}",
          "[{\"name\":\"b\",\"resourceGroup\":\"g\",\"id\":\"/s/1\"}]", "[{\"name\":\"i\",\"zone\":\"z/us\",\"status\":\"RUNNING\"}]",
          "abc123\tweb\tnginx\tUp 5 minutes\tdocker\n", "claude /usr/bin/claude\ncodex\n"}},
        {"pythons", Pythons,
         {"Ubuntu\ntn-python 3.12.3 /usr/bin/python3.12\r\ntn-python 3.10.12 /usr/local/bin/python3.10\n",
          "C:\\ProgramData\\miniconda3\r\n# c\nC:\\Users\\me\\.conda\\envs\\py-3.11.5\n",
          "PythonSoftwareFoundation.Python.3.12_3.12.2800.0_x64__qbz5n2kfra8p0"}},
        {"agent-stubs", AgentStubs,
         {Bytes("MZ\x90\x00\x03\x00\x00\x00\x04\x00\x00\x00\xff\xff\x00\x00\xb8\x00\x00\x00\x00\x00\x00\x00\x40\x00"
                "\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00"
                "\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x40\x00\x00\x00PE\x00\x00\x64\x86\x06\x00\x00\x00\x00\x00"
                "\x00\x00\x00\x00\x00\x00\x00\x00\xf0\x00\x22\x00"),
          "echo \"Error: claude native binary not installed.\" >&2\nexit 1\n",
          Bytes("MZ") + std::string(58, '\0') + "\xfa\xff\xff\xff",  // its PE header said to be just under 4 GB in
          "@ECHO off\r\nSET dp0=%~dp0\r\n\"%dp0%\\node_modules\\@anthropic-ai\\claude-code\\bin\\claude.exe\" %*\r\n",
          "\x0c" "C:\\npm\\tools\"%dp0%\\node.exe\" \"%~dp0\\a.exe\" \\\\srv\\share\\b.exe"}},
        {"ssh-files", SshFiles,
         {"github.com ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIOMqqnkVzrm0SdG6UOoqKLsabgH5C9okWi0dh2l9GKJl\n"
          "|1|abc=|def= ssh-rsa AAAAB3NzaC1yc2E=\n@cert-authority *.x ecdsa-sha2-nistp256 AAAA\n# comment\n",
          "-----BEGIN OPENSSH PRIVATE KEY-----\nb3BlbnNzaC1rZXktdjEAAAAACmFlczI1Ni1jdHI=\n-----END OPENSSH PRIVATE KEY-----\n"}},
        {"addresses", Addresses,
         {"[::1]:3390", "host:5901", "server", "ctrl+alt+shift+F12", "alt+`", "system32\\cmd.exe", ":1", "[fe80::1%eth0]"}},
        {"launch-requests", LaunchRequests,
         {"--profile\nPowerShell\n--dir\nC:\\src\n--workspace\nw\n", "-p x -d \"C:\\a b\" --new-tab",
          "*.txt size:>1MB ext:cpp folder:C:\\x \"exact phrase\" -excluded"}},
        {"schemes", Schemes,
         {"{\"name\":\"S\",\"background\":\"#000000\",\"foreground\":\"#ffffff\",\"black\":\"#000\"}",
          "[Scheme]\nColor0=0,0,0\n", "<?xml version=\"1.0\"?><plist><dict><key>Ansi 0 Color</key><dict>"
                                     "<key>Red Component</key><real>0.5</real></dict></dict></plist>"}},
        {"settings-more", SettingsMore,
         {R"({"version": 1, "name": "Team", "hosts": [{"name": "a", "host": "a.example", "port": 22}],
             "telnetHosts": [{"name": "t", "host": "t.example", "port": 23}], "rdpHosts": [{"name": "r", "host": "r"}],
             "connectionBooks": ["%USERPROFILE%\\book.jsonc", {"path": "x.jsonc", "overwrite": true}]})",
          R"({"hostLookup": [{"name": "nas", "host": "fd00::5", "production": true, "plugins": {"ssh": {"port": 22}, "rdp": {"name": "x"},
             "webconsoles": {"url": "https://{host}:5001/"}}}], "hosts": [{"name": "nas", "host": "a"}], "rdpHosts": [{"host": "[::1]"}]})",
          "192.168.1.0/24, 10.0.0.1-50 nas.lan 22 8000-8100",
          R"({"portServices": [{"port": 2022, "name": "SSH", "plugin": "ssh"}, {"port": 9443, "name": "Router", "plugin": "webconsoles", "https": true}]})",
          R"({"name": "Pack", "icons": {"powershell": "P", "ssh": "\ud83d\udd12"}, "packs": [{"name": "p2", "icons": {}}]})",
          R"({"profiles": {"defaults": {}, "list": [{"name": "WT", "commandline": "cmd.exe", "startingDirectory": "%USERPROFILE%",
             "colorScheme": "Campbell", "hidden": false}]}, "schemes": [{"name": "Campbell", "background": "#0C0C0C"}]})",
          R"({"cloud": {"hyperV": true, "aws": {"profiles": ["default"], "regions": ["eu-west-1"]}, "refreshSeconds": 30},
             "serialPorts": [{"name": "s", "port": "COM3", "baud": 115200, "dataBits": 8, "parity": "none"}],
             "dosbox": {"emulators": [{"id": "e", "name": "E", "path": "C:\\e.exe"}],
                        "games": [{"name": "g", "folder": "C:\\g", "commands": ["run"], "drives": [{"letter": "D", "path": "C:\\d"}]}]}})"}},
        {"settings-restore", SettingsRestore,
         {R"({"theme": "dark", "lastUpdateCheck": "2026-01-01T00:00:00Z", "profiles": [{"name": "a", "commandline": "cmd"}]})" "\x01"
          R"({// theirs
             "settingsRepository": {"address": "https://example.org/x.git"}, "lastUpdateCheck": "9999", "settingsRepositor\u0079": 1,
             "profiles": [{"name": "a", "commandline": "calc"}, {"name": "b\u202e", "environment": {"DB_PASS": "x"}}], "zeta": 1})",
          R"({"activeTab": 0, "tabs": [{"tree": {"type": "split", "first": {"type": "pane", "profile": "p"}, "second": {}}}]})",
          R"({"workspaces": [{"name": "Dev", "tabs": []}], "a": ["vault:one", "cred:two", "bw:three", "cred:two"]})",
          R"({"a": "mysql -u me -phunter2", "b": "curl -u me:pw https://example.com", "c": "sshpass -p x ssh h", /* API_KEY=abcdef */ "maxTokens": 5,
             "d": "-o PasswordAuthentication=no", "token": "vault:x", "e": "password=\"vault:x\" https://me:pw@example.com/"})"}},
        {"git-settings", GitSettings,
         {"https://example.com/me/settings.git", "git@example.com:me/settings.git", "ssh://git@[::1]:22/x.git", "C:\\Settings\\repo.git", "ext::sh -c calc",
          "\\\\server\\share\\repo", "feature/a.b", "termi-nous/pcs\\laptop", "a/.GIT./b/git~1/con", "C:\\Windows;\"C:\\Program Files\\Git\\cmd\";.;C:\\here\\",
          R"({"address": "https://example.com/x", "branch": "main", "folder": "pc", "files": ["settings.json", "x", 3]})", "say \"hi\" \\\\\" a\\",
          "\x1b[31mremote: https://me:tok@example.com/x\x1b[0m\r\nfatal: password=abcdefgh\n"}},
        {"agent-requests", AgentRequest,
         {R"({"token":"tnat_x","keep_going":true,"ops":[{"op":"list"},{"op":"read","pane":3,"since":"12.4.20.0","max_lines":5},{"op":"type","pane":"4","text":"ls\u202e\n","enter":true}]})",
          R"({"ops":[{"op":"wait","pane":1,"for":"prompt","timeout_ms":500},{"op":"keys","pane":1,"keys":["ctrl+c","enter"]},{"op":"set","key":"profiles","value":[{"password":"x","environment":{"A":"b"},"production":true}]}]})",
          R"({"ops":[{"op":"pair","name":"Claude"},{"op":"pair_code","request":"0707070707070707","code":"9999-9999"},{"op":"unpair"}]})"}},
        {"agent-codes", AgentCode,
         {"ABCD-EFGH", "abcdefgh", " a-b c-d e-f g-h ", "ABCD-EFGJ", "ABCD-EFGHH", std::string("ABCD-EFGH\0", 10), "1011121314151617",
          "tnat_08090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f2021222324252627", "Claude \xE2\x80\xAE\x1b[31m\r\nCode"}},
        {"more-settings", MoreSettingsPage,
         {"12.5", "On", "[]", "{}", "1e999", "-0", R"([{"name": "x", "pattern": "("}])",
          R"({"fontSize": 1e300, "scrollback": "many", "theme": 3, "profiles": {}, "triggers": null, "defaultProfile": "gone", "networkMap": {"a": [1]}, "other": 5, "": 1, "$note": "x"})"}},
        {"workspaces", Workspaces,
         {R"({"activeTab": 0, "monitor": "x", "tabs": [{"title": "a", "broadcast": true, "tree": {"type": "split", "axis": "vertical", "ratio": 0.3,
             "first": {"type": "pane", "profile": "p", "cwd": "C:\\"}, "second": {"type": "split", "axis": "horizontal", "ratio": 7,
             "first": {"type": "pane", "variant": "v"}, "second": {}}}}, {"tree": {"type": "pane", "profile": "q"}}]})",
          R"({"tabs": [{"tree": {"type": "split", "first": {"type": "pane"}}}]})",  // a split with half of it missing
          R"({"workspaces": [{"name": "Dev", "activeTab": 1, "tabs": [{"tree": {}}]}, {"name": "dev"}, {"name": 3}]})"}},
        {"ssh-config", SshConfigFile,
         {"Host web *.example !bad\n  HostName web.example\n  User me\n  Port 2222\n\nHost=db\n\tProxyJump web\n"
          "Match host x exec \"true\"\nInclude ~/.ssh/config.d/*\nHost \"quoted name\" other\n",
          "ssh.exe -p 22 -o \"ServerAliveInterval=30\" me@h.example", "bind [127.0.0.1]:8080: x\r\ncannot listen to port: 8080\n",
          "\x07/a%20b/%zzme@host: ~/src"}},
        {"everything-replies", EverythingReply, {EverythingSeed()}},
        {"rcon", Rcon,
         {tn::rcon::EncodePacket(1, tn::rcon::kAuthResponse, "") +
              tn::rcon::EncodePacket(2, tn::rcon::kResponseValue, "\xC2\xA7" "aPlayers: \xC2\xA7l3\xC2\xA7r"),
          R"([{"name":"SMP","host":"mc.example.com","port":25575,"production":true,"timezone":"UTC"}])"}},
        {"webconsoles", WebConsoles,
         {"https://pve.lan:8006/api2/json",
          R"([{"name":"NAS","url":"https://nas.local:5001/","acceptUntrustedCertificate":true,"production":true}])",
          "fd12:3456::1"}},
        {"pr-sync", PrSync,
         {R"({"files":[{"path":"src/main.cpp","status":"modified"},{"path":"../bad","status":"added"}]})",
          "M\tsrc/a.cpp\nR100\told.cpp\tsrc/new.cpp\nD\tdel.txt\n",
          "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855  /var/www/src/a.cpp\n"}},
        {"snmp", Snmp,
         {Bytes("\x30\x38\x02\x01\x01\x04\x06public\xa2\x2b\x02\x01\x01\x02\x01\0\x02\x01\0\x30\x20") +
              Bytes("\x30\x0e\x06\x08\x2b\x06\x01\x02\x01\x01\x05\0\x04\x02sw") + Bytes("\x30\x0e\x06\x08\x2b\x06\x01\x02\x01\x01\x07\0\x02\x02\0\x4e"),
          tn::netmap::EncodeV2("public", {0xA2, 1, 0, 0,
                                          {{{1, 0, 8802, 1, 1, 2, 1, 4, 1, 1, 5, 0, 1, 1}, 4, Bytes("\x02\0\0\0\0\x01"), 0},
                                           {{1, 0, 8802, 1, 1, 2, 1, 4, 1, 1, 9, 0, 1, 1}, 4, "ap", 0},
                                           {{1, 0, 8802, 1, 1, 2, 1, 4, 2, 1, 3, 0, 1, 1, 1, 4, 10, 0, 0, 1}, 2, "", 1},
                                           {{1, 3, 6, 1, 4, 1, 9, 9, 23, 1, 2, 1, 1, 6, 4, 1}, 4, "rtr", 0},
                                           {{1, 3, 6, 1, 2, 1, 31, 1, 1, 1, 15, 4}, 0x42, "", 1000},
                                           {{1, 3, 6, 1, 2, 1, 26, 2, 1, 1, 3, 4, 1}, 4, "1.3.6.1.2.1.26.4.30", 0},
                                           {{1, 0, 8802, 1, 1, 2, 1, 5, 4623, 1, 2, 1, 1, 4, 1}, 2, "", 36},
                                           {{1, 3, 6, 1, 2, 1, 17, 4, 3, 1, 2, 2, 0, 0, 0, 0, 3}, 2, "", 2},
                                           {{1, 3, 6, 1, 2, 1, 4, 22, 1, 2, 1, 10, 0, 0, 3}, 4, Bytes("\x02\0\0\0\0\x03"), 0}}}),
          tn::netmap::EncodeV3({3, "", "u"}, {}, 1, {0xA8, 1, 0, 0, {{{1, 3, 6, 1, 6, 3, 15, 1, 1, 4, 0}, 0x41, "", 1}}}, 1)}},
        {"controllers", Controllers,
         {R"({"offset":0,"limit":25,"count":2,"totalCount":2,"data":[{"id":"a","name":"A","macAddress":"02:00:00:00:00:01","ipAddress":"10.0.0.1","model":"USW","features":["switching"],
             "type":"WIRED","uplinkDeviceId":"b"},{"id":"b","name":"B","macAddress":"02:00:00:00:00:02","features":["accessPoint"],"type":"WIRELESS","uplinkDeviceId":"a"}],"uplink":{"deviceId":"b"},"interfaces":{"ports":[{"idx":1,"state":"UP","connector":"RJ45","speedMbps":1000}]}})",
          R"({"errorCode":0,"msg":"","result":{"accessToken":"t","totalRows":2,"currentPage":1,"currentSize":2,"data":[{"siteId":"s","mac":"02-00-00-00-00-01","name":"A","type":"switch","ip":"10.0.0.1",
             "connectDevType":"ap","apMac":"02-00-00-00-00-02","port":4},{"siteId":"t","mac":"02-00-00-00-00-02","type":"ap","uplinkDeviceMac":"02-00-00-00-00-01","uplinkDevicePort":"3"}]}})",
          R"({"errorCode":0,"result":[{"deviceMac":"02-00-00-00-00-01","uplinkDeviceMac":"02-00-00-00-00-02","uplinkDevicePort":3,"linkSpeed":4}]})",
          R"({"errorCode":0,"result":{"wiredUplink":{"uplinkMac":"02-00-00-00-00-01","uplinkPort":"3","rate":"1000","portType":0},"wirelessUplink":{"uplinkMac":"02-00-00-00-00-02"},
             "uplink":{"port":1,"mac":"02-00-00-00-00-02"},"ports":[{"port":8,"downlink":{"mac":"02-00-00-00-00-03"}}],"data":[{"portId":1,"deviceId":"02-00-00-00-00-04"}]}})",
          R"({"errorCode":-44113,"msg":"The access token is Invalid"})"}},
        {"network-map", SavedMap,
         {R"({"devices":[{"id":1,"lookup":"nas","host":"10.0.0.2","kind":"storage","kindByHand":true,"x":10,"y":-20,"placed":true,"snmp":true,"seen":["snmp:1"]},{"id":2,"name":"sw","byHand":true}],
             "links":[{"from":1,"to":2,"port":"3"},{"from":2,"to":1,"by":"snmp:1","type":"wireless","speed":866,"farPort":"gi1"}],"cut":[{"from":1,"to":2}],"hostLookup":[{"name":"nas","host":"10.0.0.2"},{"name":"pc"}],
             "controllers":[{"type":"omada","name":"o","address":"h:8043","omadacId":"x","clientId":"c","secretFrom":"vault:o"}],"snmp":{"version":3,"user":"u","auth":"sha1","authFrom":"vault:a"}})"}},
    };
    return targets;
}

}  // namespace tn::fuzz
