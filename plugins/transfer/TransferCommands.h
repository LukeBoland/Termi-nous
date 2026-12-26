// What the Serial and Telnet plugins share for file transfers and the hex view: their commands, the windows for
// choosing files, and where received files go. Header only, like PluginKit.h.
#pragma once

#include <atomic>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

#include "../PluginKit.h"
#include "FileTransfer.h"
#include "Utf.h"

#include <shlobj.h>

namespace tn::xfer {

// Where received files go: "fileTransfers": {"folder": ...} in settings, or Downloads.
inline std::filesystem::path ReceiveFolder() {
    const std::string set = plugin::Setting("fileTransfers")["folder"].asString();
    if (!set.empty()) return std::filesystem::path(Utf8ToWide(set));
    PWSTR folder = nullptr;
    std::filesystem::path p;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &folder))) p = folder;
    CoTaskMemFree(folder);
    return p;
}

// Whether a ZMODEM send that begins (sz on the other side) starts receiving by itself: "autoZmodem", on unless off.
inline bool AutoZmodem() { return plugin::Setting("fileTransfers")["autoZmodem"].asBool(true); }

inline bool PickFiles(HWND owner, bool many, std::vector<std::filesystem::path>& out) {
    IFileOpenDialog* dialog = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) return false;
    FILEOPENDIALOGOPTIONS options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | (many ? FOS_ALLOWMULTISELECT : 0));
    dialog->SetTitle(many ? L"Files to send" : L"File to send");
    IShellItemArray* items = nullptr;
    if (SUCCEEDED(dialog->Show(owner)) && SUCCEEDED(dialog->GetResults(&items))) {
        DWORD count = 0;
        items->GetCount(&count);
        for (DWORD i = 0; i < count; ++i) {
            IShellItem* item = nullptr;
            PWSTR path = nullptr;
            if (SUCCEEDED(items->GetItemAt(i, &item)) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
                out.emplace_back(path);
            CoTaskMemFree(path);
            if (item) item->Release();
        }
        items->Release();
    }
    dialog->Release();
    return !out.empty();
}

// XMODEM sends no name, so the file is named here.
inline bool PickSaveName(HWND owner, const std::filesystem::path& folder, std::filesystem::path& out) {
    IFileSaveDialog* dialog = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) return false;
    dialog->SetTitle(L"Save the file received as");
    dialog->SetFileName(L"received.bin");
    IShellItem* start = nullptr;
    if (SUCCEEDED(SHCreateItemFromParsingName(folder.c_str(), nullptr, IID_PPV_ARGS(&start)))) {
        dialog->SetFolder(start);
        start->Release();
    }
    bool chosen = false;
    IShellItem* item = nullptr;
    PWSTR path = nullptr;
    if (SUCCEEDED(dialog->Show(owner)) && SUCCEEDED(dialog->GetResult(&item)) &&
        SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        out = path;
        chosen = true;
    }
    CoTaskMemFree(path);
    if (item) item->Release();
    dialog->Release();
    return chosen;
}

// A transfer's failure, handed from its thread to the window's, which shows it with a Help button.
struct FailureBox {
    plugin::Mailbox mailbox;
    std::mutex mutex;
    std::string text;
};
inline FailureBox& Failures() {
    static FailureBox box;
    return box;
}
inline void OpenFailures() {
    Failures().mailbox.Open(L"TermiNousTransferFailure", [](WPARAM, LPARAM) {
        std::string text;
        {
            std::lock_guard<std::mutex> lock(Failures().mutex);
            text.swap(Failures().text);
        }
        if (!text.empty()) plugin::HelpBanner(text, 8000, HelpAt{"File transfers"});
    });
}
inline void TellOfFailure(const std::string& text) {
    {
        std::lock_guard<std::mutex> lock(Failures().mutex);
        Failures().text = text;
    }
    Failures().mailbox.Post();
}

// The commands, labelled for the kind of session ("Serial", "Telnet").
inline void AddTransferCommands(const std::string& kind, void* context, void (*add)(void*, const TnCommand*)) {
    const struct {
        const char* id;
        const char* label;
    } commands[] = {
        {"sendZ", ": Send Files with ZMODEM..."},     {"sendY", ": Send Files with YMODEM..."},
        {"sendX", ": Send a File with XMODEM..."},    {"recvZ", ": Receive Files with ZMODEM"},
        {"recvY", ": Receive Files with YMODEM"},     {"recvX", ": Receive a File with XMODEM..."},
        {"cancelTransfer", ": Cancel the File Transfer"}, {"hex", ": Show Received Bytes in Hex, or as Text"},
    };
    for (const auto& c : commands) {
        const std::string label = kind + c.label;
        const TnCommand command{c.id, label.c_str(), nullptr};
        add(context, &command);
    }
}

// Runs one of them on a session's runner. False if `id` isn't one of them.
inline bool RunTransferCommand(const std::string& id, Runner& runner, std::atomic<bool>& hex, bool alive) {
    const HWND owner = plugin::MainWindow();
    if (id == "hex") {
        hex = !hex;
        plugin::Banner(hex ? "Bytes received are shown in hex." : "Bytes received are shown as text again.", 3000);
        return true;
    }
    if (id == "cancelTransfer") {
        if (runner.Busy()) runner.Cancel("Cancelled.");
        else plugin::Banner("No file transfer is running.", 3000);
        return true;
    }
    Protocol p;
    if (id == "sendZ" || id == "recvZ") p = Protocol::ZModem;
    else if (id == "sendY" || id == "recvY") p = Protocol::YModem;
    else if (id == "sendX") p = Protocol::XModem1K;
    else if (id == "recvX") p = Protocol::XModem;
    else return false;
    if (!alive) {
        plugin::HelpBanner("This session has ended.", 4000, HelpAt{"File transfers"});
        return true;
    }
    if (runner.Busy()) {
        plugin::HelpBanner("A file transfer is already running in this session.", 4000, HelpAt{"File transfers"});
        return true;
    }
    const std::string name = ProtocolName(p);
    if (id.rfind("send", 0) == 0) {
        std::vector<std::filesystem::path> files;
        if (!PickFiles(owner, p != Protocol::XModem1K, files)) return true;
        runner.Start(MakeSender(p, files), name + ": sending");
        return true;
    }
    ReceiveOptions options;
    options.folder = ReceiveFolder();
    if (p == Protocol::XModem) {
        std::filesystem::path chosen;
        if (!PickSaveName(owner, options.folder, chosen)) return true;
        options.folder = chosen.parent_path();
        options.xmodemName = WideToUtf8(chosen.filename().wstring());
        options.replaceXmodem = true;  // the save box asked before replacing a file of that name
    }
    runner.Start(MakeReceiver(p, options), name + ": receiving");
    return true;
}

}  // namespace tn::xfer
