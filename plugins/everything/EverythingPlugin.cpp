// The Everything Search plugin: while Everything (voidtools) is running, it answers Termi-nous's Find Files window
// (Ctrl+Shift+J) instead of the built-in search (Windows Search and the active folder), finding files and folders by
// name across all drives, in Everything's own search syntax. "everything": { "useEverything": false } leaves the
// built-in search in charge. Start Everything in the command palette starts it when it is installed but not running.
#include <string>
#include <vector>

#include "../PluginKit.h"
#include "EverythingIpc.h"
#include "Utf.h"

#include <shellapi.h>

namespace {

using namespace tn;
using namespace tn::everything;

bool UseEverythingSetting() {
    if (!plugin::Host()) return true;
    return plugin::Setting("everything")["useEverything"].asBool(true);
}

std::wstring EverythingProgram() {
    for (const wchar_t* p : {L"%ProgramFiles%\\Everything\\Everything.exe", L"%ProgramFiles(x86)%\\Everything\\Everything.exe",
                             L"%ProgramFiles%\\Everything 1.5a\\Everything64.exe"}) {
        wchar_t buf[MAX_PATH * 2];
        const DWORD n = ExpandEnvironmentStringsW(p, buf, MAX_PATH * 2);
        if (n == 0 || n > MAX_PATH * 2) continue;
        const DWORD a = GetFileAttributesW(buf);
        if (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY)) return buf;
    }
    return {};
}

int SearchFiles(const char* query, unsigned maxResults, void* context, void (*add)(void*, const char*, int), char* provider,
                size_t providerSize) {
    if (!query || !add) return 0;  // null: nothing to do
    if (!query || !*query || !UseEverythingSetting() || !EverythingRunning()) return 0;
    std::vector<Hit> hits;
    std::wstring error;
    if (!EverythingSearch(Utf8ToWide(query), maxResults, hits, error)) return 0;  // the built-in search instead
    for (const Hit& h : hits) add(context, WideToUtf8(h.full()).c_str(), h.isFolder ? 1 : 0);
    plugin::CopyOut("Everything", provider, providerSize);
    return 1;
}

int Load(const TnHostApi* host, char*, size_t) {
    plugin::Host() = host;
    return 1;
}

void Unload() { plugin::Host() = nullptr; }

void Commands(void* context, void (*add)(void*, const TnCommand*)) {
    const TnCommand start{"start", "Start Everything", nullptr};
    add(context, &start);
}

void RunCommand(const char* id) {
    if (!id) return;  // null: nothing to do
    if (std::string(id) != "start") return;
    if (EverythingRunning()) {
        plugin::Banner("Everything is running already: Find Files (Ctrl+Shift+J) searches with it.", 4000);
        return;
    }
    const std::wstring program = EverythingProgram();
    if (program.empty()) {
        plugin::Banner("Everything isn't installed (voidtools.com). Find Files uses Windows Search meanwhile.", 6000);
        return;
    }
    ShellExecuteW(nullptr, L"open", program.c_str(), L"-startup", nullptr, SW_SHOWNORMAL);
    plugin::Banner("Starting Everything. Find Files (Ctrl+Shift+J) searches with it once it runs.", 5000);
}

const TnPlugin kPlugin = {
    TN_PLUGIN_API_VERSION,
    "everything",
    "Everything Search",
    "While Everything (voidtools) is running, Find Files (Ctrl+Shift+J) searches all drives with it instead of the "
    "built-in Windows Search and active folder.",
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
    nullptr,
    nullptr,
    nullptr,
    SearchFiles,
};

}  // namespace

extern "C" TN_PLUGIN_EXPORT const TnPlugin* TnGetPlugin(void) { return &kPlugin; }
