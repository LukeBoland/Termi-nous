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

namespace {

using namespace tn;

std::vector<SerialPreset> g_presets;
bool g_legacy = false;  // some came from hand-written profiles, which saving moves into "serialPorts"
std::set<struct Running*> g_running;

struct Running {
    std::unique_ptr<SerialSession> session;
    TnSessionIo io{};
};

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
    if (tell && !warnings.empty()) plugin::Banner(warnings.front(), 6000);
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
    if (!Save(error)) plugin::Banner("The serial ports couldn't be saved: " + error, 6000);
    plugin::Host()->ContributionsChanged(plugin::Host()->host, "serial");
}

int Load(const TnHostApi* host, char*, size_t) {
    plugin::Host() = host;
    Reload(true);
    return 1;
}

void Unload() {
    // The host closes the sessions first; any left are closed here, so that nothing of the plugin runs on.
    for (Running* r : std::vector<Running*>(g_running.begin(), g_running.end())) {
        r->session->Close();
        delete r;
    }
    g_running.clear();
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
    if (std::string(section) != "Serial") return;
    const TnMenuItem item{"add", "Add a serial port...", nullptr};
    add(context, &item);
}

void MenuItemChosen(const char* id) {
    if (std::string(id) == "add") EditPresets(plugin::MainWindow(), true);
}

// The computer's ports, for a configuration that asks which.
void Variants(const char*, void* context, void (*add)(void*, const TnMenuItem*)) {
    for (const SerialPortInfo& port : EnumerateSerialPorts()) {
        const std::string label = "Open " + port.name + (port.description.empty() ? "" : " - " + port.description);
        const TnMenuItem item{port.name.c_str(), label.c_str(), nullptr};
        add(context, &item);
    }
}

int OpenSession(const char* profileId, const char* variant, int, int, const TnSessionIo* io, TnSession* out,
                char* error, size_t errorSize) {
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
    r->session = std::make_unique<SerialSession>(
        settings, [r](const char* data, size_t size) { r->io.Output(r->io.context, data, size); },
        [r](int code) { r->io.Exited(r->io.context, code); });
    std::string problem;
    if (!r->session->Open(problem)) {
        delete r;
        plugin::CopyOut(problem, error, errorSize);
        return 0;
    }
    g_running.insert(r);
    out->self = r;
    out->Write = [](void* self, const char* data, size_t size) {
        static_cast<Running*>(self)->session->Write(std::string(data, size));
    };
    out->Resize = [](void*, int, int) {};
    out->Close = [](void* self) {
        auto* r = static_cast<Running*>(self);
        r->session->Close();
        g_running.erase(r);
        delete r;
    };
    return 1;
}

void Commands(void* context, void (*add)(void*, const TnCommand*)) {
    const TnCommand ports{"ports", "Serial Ports...", nullptr};
    add(context, &ports);
}

void RunCommand(const char* id) {
    if (std::string(id) == "ports") EditPresets(plugin::MainWindow(), false);
}

void ShowSettings(void* owner) { EditPresets(static_cast<HWND>(owner), false); }

void SettingsChanged() { Reload(true); }

const TnPlugin kPlugin = {
    TN_PLUGIN_API_VERSION,
    "serial",
    "Serial",
    "Sessions on serial ports, from saved configurations of speed, framing, flow control and delays.",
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
};

}  // namespace

extern "C" TN_PLUGIN_EXPORT const TnPlugin* TnGetPlugin(void) { return &kPlugin; }
