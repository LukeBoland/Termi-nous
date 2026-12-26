// The Serial plugin: sessions on serial ports from saved configurations, choosing the port when one isn't fixed.
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "../PluginKit.h"
#include "SerialConfig.h"
#include "SerialDialog.h"
#include "SerialPorts.h"
#include "SerialSession.h"
#include "../transfer/TransferCommands.h"

namespace {

using namespace tn;

std::vector<SerialPreset> g_presets;
bool g_legacy = false;  // some came from hand-written profiles, which saving moves into "serialPorts"
std::set<struct Running*> g_running;

struct Running {
    std::unique_ptr<SerialSession> session;
    TnSessionIo io{};
    std::unique_ptr<xfer::Runner> transfers;  // file transfers over its line
    std::atomic<bool> hex{false};             // bytes received shown in hex
};

// What arrives: to a file transfer if one is running (or starting), or else to the terminal, as text or in hex.
void Arrived(Running* r, const char* data, size_t size) {
    if (r->transfers && r->transfers->Incoming(data, size)) return;
    if (r->hex) {
        const std::string lines = xfer::HexLines(data, size);
        r->io.Output(r->io.context, lines.data(), lines.size());
    } else {
        r->io.Output(r->io.context, data, size);
    }
}

// The session in use, if it is one of this plugin's.
Running* Active() {
    void* context = nullptr;
    if (!plugin::Host()->GetActiveSession(plugin::Host()->host, &context, [](void* c, const TnActiveSession* s) {
            *static_cast<void**>(c) = s->sessionContext;
        }))
        return nullptr;
    for (Running* r : g_running)
        if (context && r->io.context == context) return r;
    return nullptr;
}

std::string ProfileId(const SerialPreset& p) { return "preset:" + p.name; }

const SerialPreset* FindPreset(const std::string& profileId) {
    for (const SerialPreset& p : g_presets)
        if (ProfileId(p) == profileId) return &p;
    return nullptr;
}

void Reload(bool tell) {
    Json root = Json::MakeObject();
    root.set("serialPorts", plugin::Setting("serialPorts"));
    root.set("profiles", plugin::Setting("profiles"));
    std::vector<std::string> warnings;
    g_presets = LoadSerialPresets(root, &warnings);
    g_legacy = false;
    const Json& profiles = root["profiles"];
    for (size_t i = 0; profiles.isArray() && i < profiles.size(); ++i)
        if (profiles.at(i)["type"].asString() == "serial") g_legacy = true;
    if (tell) plugin::Warn(warnings);
}

bool Save(std::string& error) {
    Json list = Json::MakeArray();
    for (const SerialPreset& p : g_presets) list.push(SerialToJson(p));
    if (!plugin::SaveSetting("serialPorts", list, &error)) return false;
    if (g_legacy) {
        // They are in "serialPorts" now, so not in "profiles" as well.
        const Json profiles = plugin::Setting("profiles");
        Json kept = Json::MakeArray();
        for (size_t i = 0; profiles.isArray() && i < profiles.size(); ++i)
            if (profiles.at(i)["type"].asString() != "serial") kept.push(profiles.at(i));
        if (!plugin::SaveSetting("profiles", kept, &error)) return false;
        g_legacy = false;
    }
    return true;
}

void EditPresets(HWND owner, bool addOne) {
    std::vector<SerialPreset> presets = g_presets;
    if (!EditSerialPresets(owner, presets, addOne)) return;
    g_presets = presets;
    std::string error;
    if (!Save(error)) plugin::ErrorBanner("The serial ports couldn't be saved: " + error, 6000, kHelpSettingsFile);
    plugin::Host()->ContributionsChanged(plugin::Host()->host, "serial");
}

int Load(const TnHostApi* host, char*, size_t) {
    plugin::Host() = host;
    xfer::OpenFailures();
    Reload(true);
    return 1;
}

void Unload() {
    // The host closes the sessions first; any left are closed here, so that nothing of the plugin runs on.
    for (Running* r : std::vector<Running*>(g_running.begin(), g_running.end())) {
        r->transfers->Stop();
        r->session->Close();
        delete r;
    }
    g_running.clear();
    xfer::Failures().mailbox.Close();
    g_presets.clear();
    plugin::Host() = nullptr;
}

void Sections(void* context, void (*add)(void*, const TnSection*)) {
    const TnSection s{"Serial", 0x8E44AD, "No serial ports"};
    add(context, &s);
}

void Profiles(void* context, void (*add)(void*, const TnProfile*)) {
    for (const SerialPreset& preset : g_presets) {
        const std::string id = ProfileId(preset), name = "Serial: " + preset.name;
        TnProfile p{};
        p.id = id.c_str();
        p.name = name.c_str();
        p.section = "Serial";
        p.kind = "serial";
        p.icon = "\xE2\x8C\x81";
        p.color = 0x8E44AD;
        p.sessionName = preset.name.c_str();
        p.flags = TN_PROFILE_PLUGIN_SESSION | (preset.serial.port.empty() ? TN_PROFILE_CHOOSE_VARIANT : 0);
        add(context, &p);
    }
}

void SectionMenu(const char* section, void* context, void (*add)(void*, const TnMenuItem*)) {
    if (!section || !add) return;  // null: nothing to do
    if (std::string(section) != "Serial") return;
    const TnMenuItem item{"add", "Add a serial port...", nullptr};
    add(context, &item);
    // The ports' drivers and COM numbers, under "Ports (COM & LPT)".
    const TnMenuItem windows{"windowsSettings", "Ports in Device Manager...", "Windows"};
    add(context, &windows);
}

void MenuItemChosen(const char* id) {
    if (!id) return;  // null: nothing to do
    if (std::string(id) == "add") EditPresets(plugin::MainWindow(), true);
    else if (std::string(id) == "windowsSettings") plugin::OpenWindowsSettings(L"devmgmt.msc", "Device Manager");
}

// The computer's ports, for a configuration that asks which.
void Variants(const char*, void* context, void (*add)(void*, const TnMenuItem*)) {
    if (!add) return;  // null: nothing to do
    for (const SerialPortInfo& port : EnumerateSerialPorts()) {
        const std::string label = "Open " + port.name + (port.description.empty() ? "" : " - " + port.description);
        const TnMenuItem item{port.name.c_str(), label.c_str(), nullptr};
        add(context, &item);
    }
}

int OpenSession(const char* profileId, const char* variant, int, int, const TnSessionIo* io, TnSession* out,
                char* error, size_t errorSize) {
    if (!profileId || !io || !out) return 0;  // null: nothing to do
    const SerialPreset* preset = FindPreset(profileId);
    if (!preset) {
        plugin::CopyOut("That serial configuration is no longer saved.", error, errorSize);
        return 0;
    }
    SerialSettings settings = preset->serial;
    if (settings.port.empty()) settings.port = variant ? variant : "";
    if (!IsPortName(settings.port)) {
        plugin::CopyOut("Choose a port to open.", error, errorSize);
        return 0;
    }
    auto* r = new Running;
    r->io = *io;
    r->transfers = std::make_unique<xfer::Runner>(
        [r](const std::string& bytes) { r->session->WriteRaw(bytes); },
        [r](const std::string& text) { r->io.Output(r->io.context, text.data(), text.size()); });
    if (xfer::AutoZmodem()) r->transfers->SetAutoReceive(xfer::ReceiveFolder());
    r->transfers->SetOnFailure(xfer::TellOfFailure);
    r->session = std::make_unique<SerialSession>(
        settings, [r](const char* data, size_t size) { Arrived(r, data, size); },
        [r](int code) {
            r->transfers->Cancel("The port closed.");
            r->io.Exited(r->io.context, code);
        });
    std::string problem;
    if (!r->session->Open(problem)) {
        delete r;
        plugin::CopyOut(problem, error, errorSize);
        return 0;
    }
    g_running.insert(r);
    out->self = r;
    out->Write = [](void* self, const char* data, size_t size) {
        auto* r = static_cast<Running*>(self);
        const std::string typed(data, size);
        // While a file goes, typing doesn't: Ctrl+C or Esc stops it.
        if (r->transfers->Busy()) {
            if (typed.find('\x03') != std::string::npos || typed == "\x1b") r->transfers->Cancel("Cancelled.");
            return;
        }
        r->session->Write(typed);
    };
    out->Resize = [](void*, int, int) {};
    out->Close = [](void* self) {
        auto* r = static_cast<Running*>(self);
        r->transfers->Stop();
        r->session->Close();
        g_running.erase(r);
        delete r;
    };
    return 1;
}

void Commands(void* context, void (*add)(void*, const TnCommand*)) {
    const TnCommand ports{"ports", "Serial Ports...", nullptr};
    add(context, &ports);
    xfer::AddTransferCommands("Serial", context, add);
}

void RunCommand(const char* id) {
    if (!id) return;  // null: nothing to do
    if (std::string(id) == "ports") return EditPresets(plugin::MainWindow(), false);
    Running* r = Active();
    if (!r) return plugin::HelpBanner("Switch to a serial session first.", 4000, HelpAt{"File transfers"});
    xfer::RunTransferCommand(id, *r->transfers, r->hex, r->session->alive());
}

void ShowSettings(void* owner) { EditPresets(static_cast<HWND>(owner), false); }

void SettingsChanged() {
    Reload(true);
    for (Running* r : g_running) r->transfers->SetAutoReceive(xfer::AutoZmodem() ? xfer::ReceiveFolder() : std::filesystem::path());
}

void GetSettingsTab(void* context, void (*provide)(void*, const TnSettingsTab*)) {
    if (!provide) return;
    std::vector<std::pair<std::string, std::string>> items;
    items.push_back({"Saved serial presets", std::to_string(g_presets.size())});
    for (const SerialPreset& p : g_presets) {
        std::string v = (p.serial.port.empty() ? std::string("Ask port") : p.serial.port) + "  " + DescribeSerial(p.serial);
        items.push_back({"Preset: " + p.name, std::move(v)});
    }
    const std::vector<std::pair<std::string, std::string>> actions = {
        {"manage", "Manage Serial Presets..."},
        {"add", "Add Preset..."},
    };
    plugin::ProvideSettingsTab(
        context, provide, "Serial",
        "Saved serial COM port presets with speed, framing, flow control, and X/Y/ZMODEM file transfers.",
        "Presets are stored under \"serialPorts\" in settings.json.", items, actions);
}

int RunSettingsAction(const char* actionId, void* owner) {
    if (!actionId) return 0;
    HWND w = owner ? static_cast<HWND>(owner) : plugin::MainWindow();
    const std::string id(actionId);
    if (id == "manage") { EditPresets(w, false); return 1; }
    if (id == "add") { EditPresets(w, true); return 1; }
    return 0;
}

const TnPlugin kPlugin = {
    TN_PLUGIN_API_VERSION,
    "serial",
    "Serial",
    "Sessions on serial ports, from saved configurations of speed, framing, flow control and delays; files sent and "
    "received with XMODEM, YMODEM and ZMODEM; and bytes received shown in hex.",
    "1.0",
    Load,
    nullptr,
    Unload,
    Sections,
    Profiles,
    SectionMenu,
    MenuItemChosen,
    Variants,
    OpenSession,
    Commands,
    RunCommand,
    ShowSettings,
    nullptr,
    SettingsChanged,
    nullptr,  // VariantChosen
    nullptr,  // HandleAction
    nullptr,  // SearchFiles
    nullptr,  // ListSecrets
    nullptr,  // ReadSecret
    GetSettingsTab,
    RunSettingsAction,
};

}  // namespace

extern "C" TN_PLUGIN_EXPORT const TnPlugin* TnGetPlugin(void) { return &kPlugin; }
