// The Cloud & VMs plugin: a tab of running Hyper-V virtual machines and cloud CLI targets (AWS SSM, Azure Bastion /
// Azure CLI, GCP IAP), discovered asynchronously in the background across configured profiles and regions, plus
// saved/marked hosts with Production warnings and timezone settings.
#include <algorithm>
#include <atomic>
#include <cctype>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include "../PluginKit.h"
#include "CloudDialog.h"
#include "CloudDiscovery.h"
#include "Utf.h"

namespace {

using namespace tn;
using namespace tn::cloud;

constexpr char kSection[] = "Cloud & VMs";
constexpr ULONGLONG kRefreshAfterMs = 15000;  // opening the menu refreshes at most this often
constexpr unsigned long kProbeTimeoutMs = 15000;

std::string LowerAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

struct ToolPaths {
    std::wstring powershell;
    std::wstring vmconnect;
    std::wstring virtmgmt;
    bool hypervInstalled = false;
    std::wstring aws;
    std::wstring az;
    std::wstring gcloud;

    bool AnyEnabled(const CloudSettings& s) const {
        return (s.hyperv && hypervInstalled && !powershell.empty()) || (s.awsSsm && !aws.empty()) ||
               (s.azure && !az.empty()) || (s.gcp && !gcloud.empty());
    }
};

struct ProviderResult {
    bool probed = false;
    bool answered = false;
    std::vector<CloudTarget> targets;
    bool operator==(const ProviderResult&) const = default;
};

struct DiscoveryResult {
    ProviderResult hyperv;
    ProviderResult aws;
    ProviderResult azure;
    ProviderResult gcp;
    bool operator==(const DiscoveryResult&) const = default;
};

CloudSettings g_settings;
ToolPaths g_tools;
DiscoveryResult g_found;
std::vector<CloudTarget> g_shown;
bool g_looked = false;

std::thread g_worker;
std::atomic<bool> g_busy{false};
std::atomic<bool> g_cancel{false};
HANDLE g_job = nullptr;
DiscoveryResult g_result;
ULONGLONG g_lastLook = 0;
plugin::Mailbox g_mailbox;

std::wstring Expand(const wchar_t* s) {
    wchar_t buf[32768];
    const DWORD n = ExpandEnvironmentStringsW(s, buf, 32768);
    return n > 0 && n <= 32768 ? std::wstring(buf) : std::wstring();
}

bool IsFile(const std::wstring& p) {
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

bool PathExists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

// Looks for a program on PATH (trying each extension) or in usual installer folders.
std::wstring FindProgram(const wchar_t* name, std::initializer_list<const wchar_t*> exts,
                         std::initializer_list<const wchar_t*> usual) {
    wchar_t found[MAX_PATH];
    for (const wchar_t* ext : exts) {
        if (SearchPathW(nullptr, name, ext, MAX_PATH, found, nullptr)) return found;
    }
    for (const wchar_t* u : usual) {
        const std::wstring p = Expand(u);
        if (IsFile(p)) return p;
    }
    return {};
}

void FindTools() {
    g_tools = ToolPaths{};
    g_tools.powershell = FindProgram(L"powershell", {L".exe"},
                                     {L"%SystemRoot%\\System32\\WindowsPowerShell\\v1.0\\powershell.exe"});
    g_tools.vmconnect = FindProgram(L"vmconnect", {L".exe"}, {L"%SystemRoot%\\System32\\vmconnect.exe"});
    g_tools.virtmgmt = Expand(L"%SystemRoot%\\System32\\virtmgmt.msc");
    if (!IsFile(g_tools.virtmgmt)) g_tools.virtmgmt.clear();

    const std::wstring vmms = Expand(L"%SystemRoot%\\System32\\vmms.exe");
    const std::wstring hvMod = Expand(L"%SystemRoot%\\System32\\WindowsPowerShell\\v1.0\\Modules\\Hyper-V");
    g_tools.hypervInstalled = IsFile(vmms) || PathExists(hvMod);

    g_tools.aws = FindProgram(L"aws", {L".exe", L".cmd"},
                              {L"%ProgramFiles%\\Amazon\\AWSCLIV2\\aws.exe",
                               L"%ProgramFiles(x86)%\\Amazon\\AWSCLIV2\\aws.exe"});
    g_tools.az = FindProgram(L"az", {L".cmd", L".exe"},
                             {L"%ProgramFiles%\\Microsoft SDKs\\Azure\\CLI2\\wbin\\az.cmd",
                              L"%ProgramFiles(x86)%\\Microsoft SDKs\\Azure\\CLI2\\wbin\\az.cmd"});
    g_tools.gcloud = FindProgram(L"gcloud", {L".cmd", L".exe"},
                                 {L"%LOCALAPPDATA%\\Google\\Cloud SDK\\google-cloud-sdk\\bin\\gcloud.cmd",
                                  L"%ProgramFiles(x86)%\\Google\\Cloud SDK\\google-cloud-sdk\\bin\\gcloud.cmd",
                                  L"%ProgramFiles%\\Google\\Cloud SDK\\google-cloud-sdk\\bin\\gcloud.cmd"});
}

std::vector<CloudScope> ScopesFor(const CloudSettings& s, Provider p) {
    std::vector<CloudScope> out;
    for (const CloudScope& sc : s.scopes) {
        if (sc.provider == p) out.push_back(sc);
    }
    return out;
}

void RebuildShown() {
    g_shown.clear();
    const std::string psExe = WideToUtf8(g_tools.powershell);
    const std::string vmcExe = WideToUtf8(g_tools.vmconnect);
    const std::string awsExe = WideToUtf8(g_tools.aws);
    const std::string azExe = WideToUtf8(g_tools.az);
    const std::string gcloudExe = WideToUtf8(g_tools.gcloud);

    auto appendDiscovered = [&](const ProviderResult& r) {
        for (CloudTarget t : r.targets) {
            if (t.commandLine.empty()) continue;
            ApplyCloudMarkings(t, g_settings, nullptr);
            g_shown.push_back(std::move(t));
        }
    };
    appendDiscovered(g_found.hyperv);
    appendDiscovered(g_found.aws);
    appendDiscovered(g_found.azure);
    appendDiscovered(g_found.gcp);

    // Append saved Cloud/VM hosts that are not already represented in the discovered targets.
    // A provider turned off in settings has none of its saved hosts listed either.
    for (const CloudHost& h : g_settings.hosts) {
        if (!ProviderEnabled(g_settings, h.provider)) continue;
        const bool alreadyDiscovered =
            std::any_of(g_shown.begin(), g_shown.end(), [&](const CloudTarget& t) { return MatchesHost(h, t); });
        if (alreadyDiscovered) continue;
        CloudTarget saved = MakeSavedCloudTarget(psExe, vmcExe, awsExe, azExe, gcloudExe, h, g_settings);
        if (!saved.commandLine.empty()) g_shown.push_back(std::move(saved));
    }
}

// "cloud" in settings.json, with the host lookup list's cloud hosts among its own.
CloudSettings ReadSettings() {
    Json j = plugin::Setting("cloud");
    if (const Json hosts = plugin::Hosts(); !hosts.isNull()) j.set("hosts", hosts);
    return ParseCloudSettings(j);
}

void Look() {
    if (g_busy) return;
    if (!g_tools.AnyEnabled(g_settings)) {
        const bool changed = !(g_found == DiscoveryResult{}) || !g_looked;
        g_found = DiscoveryResult{};
        g_looked = true;
        RebuildShown();
        if (changed && plugin::Host()) plugin::Host()->ContributionsChanged(plugin::Host()->host, "cloud");
        return;
    }

    g_busy = true;
    g_cancel = false;
    g_lastLook = GetTickCount64();
    g_job = plugin::MakeKillJob();
    HANDLE job = g_job;

    g_worker = std::thread([tools = g_tools, settings = g_settings, job] {
        DiscoveryResult res;
        Guarded("Looking for virtual machines and cloud instances", [&] {

            // 1. Hyper-V VMs
            if (!g_cancel && settings.hyperv && tools.hypervInstalled && !tools.powershell.empty()) {
                res.hyperv.probed = true;
                std::string output;
                unsigned long code = 1;
                const std::string psExe = WideToUtf8(tools.powershell);
                const std::string vmcExe = WideToUtf8(tools.vmconnect);
                const std::wstring cmd = Utf8ToWide(HyperVListCommand(psExe));
                if (plugin::RunAndRead(cmd, kProbeTimeoutMs, output, job, &code) && code == 0) {
                    res.hyperv.answered = true;
                    for (const HyperVVm& vm : ParseHyperVVms(output)) {
                        CloudTarget t = MakeHyperVTarget(psExe, vmcExe, vm, settings);
                        ApplyCloudMarkings(t, settings, nullptr);
                        res.hyperv.targets.push_back(std::move(t));
                    }
                }
            }

            // 2. AWS SSM (across configured scopes, or legacy single profile/region)
            if (!g_cancel && settings.awsSsm && !tools.aws.empty()) {
                res.aws.probed = true;
                const std::string awsExe = WideToUtf8(tools.aws);
                const std::vector<CloudScope> scopes = ScopesFor(settings, Provider::AwsSsm);
                if (scopes.empty()) {
                    std::string output;
                    unsigned long code = 1;
                    const std::wstring cmd = Utf8ToWide(AwsSsmListCommand(awsExe, settings));
                    if (plugin::RunAndRead(cmd, kProbeTimeoutMs, output, job, &code) && code == 0) {
                        res.aws.answered = true;
                        for (const AwsSsmInstance& inst : ParseAwsSsmInstances(output)) {
                            CloudTarget t = MakeAwsSsmTarget(awsExe, inst, settings, false);
                            ApplyCloudMarkings(t, settings, nullptr);
                            res.aws.targets.push_back(std::move(t));
                        }
                    }
                } else {
                    for (const CloudScope& sc : scopes) {
                        if (g_cancel) break;
                        const CloudSettings eff = ScopedSettings(settings, sc);
                        std::string output;
                        unsigned long code = 1;
                        const std::wstring cmd = Utf8ToWide(AwsSsmListCommand(awsExe, eff));
                        if (plugin::RunAndRead(cmd, kProbeTimeoutMs, output, job, &code) && code == 0) {
                            res.aws.answered = true;
                            for (const AwsSsmInstance& inst : ParseAwsSsmInstances(output)) {
                                CloudTarget t = MakeAwsSsmTarget(awsExe, inst, eff, true);
                                ApplyCloudMarkings(t, settings, &sc);
                                res.aws.targets.push_back(std::move(t));
                            }
                        }
                    }
                }
            }

            // 3. Azure Bastion / Azure CLI (across configured scopes, or active default subscription)
            if (!g_cancel && settings.azure && !tools.az.empty()) {
                res.azure.probed = true;
                const std::string azExe = WideToUtf8(tools.az);
                const std::vector<CloudScope> scopes = ScopesFor(settings, Provider::Azure);
                auto probeAzure = [&](const CloudScope* sc, bool tagScope) {
                    const std::string sub = sc ? sc->profile : std::string();
                    const std::string locFilter = sc ? LowerAscii(sc->region) : std::string();
                    std::string vmOutput;
                    unsigned long code = 1;
                    const std::wstring vmCmd = Utf8ToWide(AzureVmListCommand(azExe, sub));
                    if (plugin::RunAndRead(vmCmd, kProbeTimeoutMs, vmOutput, job, &code) && code == 0) {
                        res.azure.answered = true;
                        const std::vector<AzureVm> vms = ParseAzureVms(vmOutput);
                        std::vector<AzureBastionHost> bastions;
                        if (!vms.empty() && settings.azureBastion.empty() && !g_cancel) {
                            std::string bOutput;
                            unsigned long bCode = 1;
                            const std::wstring bCmd = Utf8ToWide(AzureBastionListCommand(azExe, sub));
                            if (plugin::RunAndRead(bCmd, kProbeTimeoutMs, bOutput, job, &bCode) && bCode == 0) {
                                bastions = ParseAzureBastions(bOutput);
                            }
                        }
                        for (const AzureVm& vm : vms) {
                            if (!locFilter.empty() && LowerAscii(vm.location) != locFilter) continue;
                            CloudTarget t = MakeAzureTarget(azExe, vm, bastions, settings, sub, tagScope);
                            ApplyCloudMarkings(t, settings, sc);
                            res.azure.targets.push_back(std::move(t));
                        }
                    }
                };
                if (scopes.empty()) {
                    probeAzure(nullptr, false);
                } else {
                    for (const CloudScope& sc : scopes) {
                        if (g_cancel) break;
                        probeAzure(&sc, true);
                    }
                }
            }

            // 4. GCP IAP (across configured project/zone scopes, or legacy single project)
            if (!g_cancel && settings.gcp && !tools.gcloud.empty()) {
                res.gcp.probed = true;
                const std::string gcloudExe = WideToUtf8(tools.gcloud);
                const std::vector<CloudScope> scopes = ScopesFor(settings, Provider::GcpIap);
                if (scopes.empty()) {
                    std::string output;
                    unsigned long code = 1;
                    // gcpZone, a zone (us-central1-a) or a region (us-central1), narrows the list as a scope's does.
                    const std::string zoneFilter = LowerAscii(settings.gcpZone);
                    const std::wstring cmd = Utf8ToWide(GcpInstancesListCommand(gcloudExe, settings));
                    if (plugin::RunAndRead(cmd, kProbeTimeoutMs, output, job, &code) && code == 0) {
                        res.gcp.answered = true;
                        for (const GcpInstance& inst : ParseGcpInstances(output)) {
                            const std::string z = LowerAscii(inst.zone);
                            if (!zoneFilter.empty() && z != zoneFilter && z.rfind(zoneFilter + "-", 0) != 0) continue;
                            CloudTarget t = MakeGcpIapTarget(gcloudExe, inst, settings, false);
                            ApplyCloudMarkings(t, settings, nullptr);
                            res.gcp.targets.push_back(std::move(t));
                        }
                    }
                } else {
                    for (const CloudScope& sc : scopes) {
                        if (g_cancel) break;
                        const CloudSettings eff = ScopedSettings(settings, sc);
                        const std::string regFilter = LowerAscii(sc.region);
                        std::string output;
                        unsigned long code = 1;
                        const std::wstring cmd = Utf8ToWide(GcpInstancesListCommand(gcloudExe, eff));
                        if (plugin::RunAndRead(cmd, kProbeTimeoutMs, output, job, &code) && code == 0) {
                            res.gcp.answered = true;
                            for (const GcpInstance& inst : ParseGcpInstances(output)) {
                                const std::string z = LowerAscii(inst.zone);
                                if (!regFilter.empty() && z != regFilter && z.rfind(regFilter + "-", 0) != 0) continue;
                                CloudTarget t = MakeGcpIapTarget(gcloudExe, inst, eff, true);
                                ApplyCloudMarkings(t, settings, &sc);
                                res.gcp.targets.push_back(std::move(t));
                            }
                        }
                    }
                }
            }

        });

        if (!g_cancel) {
            g_result = std::move(res);
            g_mailbox.Post();
        }
    });
}

void Looked() {
    if (g_worker.joinable()) g_worker.join();
    if (g_job) CloseHandle(g_job);
    g_job = nullptr;
    g_busy = false;
    g_lastLook = GetTickCount64();
    const bool first = !g_looked;
    g_looked = true;
    if (g_result == g_found && !first) {
        if (plugin::Host()) plugin::Host()->ContributionsChanged(plugin::Host()->host, "cloud");
        return;
    }
    g_found = std::move(g_result);
    RebuildShown();
    if (plugin::Host()) plugin::Host()->ContributionsChanged(plugin::Host()->host, "cloud");
}

void ShowSettings(void* owner) {
    CloudSettings edited = g_settings;
    HWND hwndOwner = static_cast<HWND>(owner ? owner : plugin::MainWindow());
    if (!ShowCloudSettingsDialog(hwndOwner, edited, g_shown)) return;
    std::string err;
    const Json hosts = CloudSettingsToJson(edited)["hosts"];
    bool saved = plugin::SaveHosts(hosts.isArray() ? hosts : Json::MakeArray(), &err);
    if (saved) {
        CloudSettings rest = edited;
        rest.hosts.clear();
        Json j = CloudSettingsToJson(rest);
        // Its own hosts, now without the lookup list's.
        if (const Json own = plugin::Setting("cloud")["hosts"]; own.size() > 0) j.set("hosts", own);
        saved = plugin::SaveSetting("cloud", j, &err);
    }
    if (!saved) {
        plugin::ErrorBanner("Couldn't save Cloud & VMs settings: " + err, 5000, kHelpSettingsFile);
        return;
    }
    g_settings = std::move(edited);
    RebuildShown();
    if (plugin::Host()) plugin::Host()->ContributionsChanged(plugin::Host()->host, "cloud");
    Look();
}

int Load(const TnHostApi* host, char* error, size_t errorSize) {
    plugin::Host() = host;
    if (!g_mailbox.Open(L"TermiNousCloudPlugin", [](WPARAM, LPARAM) { Looked(); })) {
        plugin::CopyOut("Its window couldn't be made.", error, errorSize);
        plugin::Host() = nullptr;
        return 0;
    }
    g_settings = ReadSettings();
    FindTools();
    RebuildShown();
    Look();
    return 1;
}

void Unload() {
    g_cancel = true;
    plugin::EndJobAndJoin(g_job, g_worker);  // ends any running CLI probe at once
    g_busy = false;
    g_mailbox.Close();
    g_found = DiscoveryResult{};
    g_shown.clear();
    g_looked = false;
    plugin::Host() = nullptr;
}

void Sections(void* context, void (*add)(void*, const TnSection*)) {
    if (!add) return;
    const char* emptyText = g_tools.AnyEnabled(g_settings)
                                ? "No running VMs or cloud instances found"
                                : "No Hyper-V or cloud CLIs (aws, az, gcloud) found";
    const TnSection s{kSection, 0x00A4EF, emptyText};
    add(context, &s);
}

void Profiles(void* context, void (*add)(void*, const TnProfile*)) {
    if (!add) return;
    for (const CloudTarget& t : g_shown) {
        TnProfile p{};
        p.id = t.profileId.c_str();
        p.name = t.displayName.c_str();
        p.section = kSection;
        p.kind = t.kind.c_str();
        p.icon = t.provider == Provider::HyperV ? "\xF0\x9F\x96\xA5" : "\xE2\x98\x81";
        p.color = t.color;
        p.commandLine = t.commandLine.c_str();
        p.sessionName = t.sessionName.c_str();
        p.flags = t.production ? TN_PROFILE_PRODUCTION : 0;
        p.timezone = t.timezone.empty() ? nullptr : t.timezone.c_str();
        add(context, &p);
    }
}

void SectionMenu(const char* section, void* context, void (*add)(void*, const TnMenuItem*)) {
    if (!section || !add) return;  // null: nothing to do
    if (std::string(section) != kSection) return;
    if (g_tools.AnyEnabled(g_settings)) {
        if (!g_busy && GetTickCount64() - g_lastLook > kRefreshAfterMs) Look();
        if (g_found.hyperv.probed && !g_found.hyperv.answered) {
            const TnMenuItem item{"refresh", "Hyper-V didn't answer (check permissions)", nullptr};
            add(context, &item);
        }
        if (g_found.aws.probed && !g_found.aws.answered) {
            const TnMenuItem item{"refresh", "AWS SSM didn't answer (check credentials)", nullptr};
            add(context, &item);
        }
        if (g_found.azure.probed && !g_found.azure.answered) {
            const TnMenuItem item{"refresh", "Azure CLI didn't answer (run az login)", nullptr};
            add(context, &item);
        }
        if (g_found.gcp.probed && !g_found.gcp.answered) {
            const TnMenuItem item{"refresh", "GCP CLI didn't answer (run gcloud auth login)", nullptr};
            add(context, &item);
        }
        // The section's own "nothing found" text only shows on a menu with no rows, and this one always has some.
        if (g_shown.empty() && g_looked && !g_busy) {
            const TnMenuItem none{"refresh", "No running VMs or cloud instances found", nullptr};
            add(context, &none);
        }
        const TnMenuItem refresh{"refresh", g_busy ? "Looking for VMs and cloud targets..." : "Look again", nullptr};
        add(context, &refresh);
    }
    if (!g_tools.AnyEnabled(g_settings)) {
        const TnMenuItem none{"settings", "No Hyper-V or cloud CLIs (aws, az, gcloud) found, or all turned off", nullptr};
        add(context, &none);
    }
    const TnMenuItem manage{"settings", "Cloud Hosts, Profiles & Regions...", nullptr};
    add(context, &manage);
    if (!g_tools.virtmgmt.empty()) {
        const TnMenuItem hv{"hyperv-mgr", "Hyper-V Manager...", "Windows"};
        add(context, &hv);
    }
}

void MenuItemChosen(const char* id) {
    if (!id) return;  // null: nothing to do
    const std::string s(id);
    if (s == "refresh") {
        FindTools();
        Look();
    } else if (s == "settings") {
        ShowSettings(plugin::MainWindow());
    } else if (s == "hyperv-mgr" && !g_tools.virtmgmt.empty()) {
        plugin::OpenWindowsSettings(g_tools.virtmgmt.c_str(), "Hyper-V Manager");
    }
}

void Commands(void* context, void (*add)(void*, const TnCommand*)) {
    if (!add) return;
    const TnCommand refresh{"refresh", "Look for Hyper-V VMs and Cloud Targets", nullptr};
    add(context, &refresh);
    const TnCommand cfg{"settings", "Cloud Hosts, Profiles & Regions...", nullptr};
    add(context, &cfg);
}

void RunCommand(const char* id) {
    if (!id) return;  // null: nothing to do
    const std::string s(id);
    if (s == "refresh") {
        FindTools();
        Look();
    } else if (s == "settings") {
        ShowSettings(plugin::MainWindow());
    }
}

void SettingsChanged() {
    g_settings = ReadSettings();
    FindTools();
    RebuildShown();
    if (plugin::Host()) plugin::Host()->ContributionsChanged(plugin::Host()->host, "cloud");
    Look();
}

void GetSettingsTab(void* context, void (*provide)(void*, const TnSettingsTab*)) {
    if (!provide) return;
    auto providerLabel = [](Provider p) -> std::string {
        switch (p) {
            case Provider::HyperV: return "hyperv";
            case Provider::AwsSsm: return "aws";
            case Provider::Azure: return "azure";
            case Provider::GcpIap: return "gcp";
        }
        return "cloud";
    };
    std::vector<std::pair<std::string, std::string>> items;
    items.push_back({"Hyper-V VMs", g_settings.hyperv ? ("Enabled (" + g_settings.hypervMode + ")") : "Disabled"});
    items.push_back({"AWS SSM", g_settings.awsSsm
                                    ? ("Enabled" +
                                       (g_settings.awsProfile.empty() ? std::string() : " | profile: " + g_settings.awsProfile) +
                                       (g_settings.awsRegion.empty() ? std::string() : " | region: " + g_settings.awsRegion))
                                    : "Disabled"});
    items.push_back({"Azure Bastion", g_settings.azure
                                          ? ("Enabled" +
                                             (g_settings.azureBastion.empty() ? std::string() : " | bastion: " + g_settings.azureBastion))
                                          : "Disabled"});
    items.push_back({"GCP IAP", g_settings.gcp
                                    ? ("Enabled" +
                                       (g_settings.gcpProject.empty() ? std::string() : " | project: " + g_settings.gcpProject) +
                                       (g_settings.gcpZone.empty() ? std::string() : " | zone: " + g_settings.gcpZone))
                                    : "Disabled"});
    items.push_back({"Profile / region scopes", std::to_string(g_settings.scopes.size())});
    for (const CloudScope& sc : g_settings.scopes) {
        std::string v = providerLabel(sc.provider);
        if (!sc.profile.empty()) v += " profile=" + sc.profile;
        if (!sc.region.empty()) v += " region=" + sc.region;
        if (sc.production) v += "  [PROD]";
        if (!sc.timezone.empty()) v += "  (" + sc.timezone + ")";
        items.push_back({"Scope", std::move(v)});
    }
    items.push_back({"Saved / marked cloud hosts", std::to_string(g_settings.hosts.size())});
    for (const CloudHost& h : g_settings.hosts) {
        std::string v = providerLabel(h.provider) + ":" + h.target;
        if (!h.profile.empty()) v += " (" + h.profile + ")";
        if (!h.region.empty()) v += " [" + h.region + "]";
        if (h.production) v += "  [PROD]";
        if (!h.timezone.empty()) v += "  (" + h.timezone + ")";
        items.push_back({"Host: " + (h.name.empty() ? h.target : h.name), std::move(v)});
    }
    const std::vector<std::pair<std::string, std::string>> actions = {
        {"configure", "Configure Cloud & VMs..."},
        {"refresh", "Refresh Discovery"},
    };
    plugin::ProvideSettingsTab(
        context, provide, "Cloud & VMs",
        "Hyper-V VMs, AWS SSM, Azure Bastion, and GCP IAP profiles, regions, saved hosts, Production flags, and timezones.",
        "Stored under \"cloud\" in settings.json.", items, actions);
}

int RunSettingsAction(const char* actionId, void* owner) {
    if (!actionId) return 0;
    const std::string id(actionId);
    if (id == "configure") {
        ShowSettings(owner ? owner : plugin::MainWindow());
        return 1;
    }
    if (id == "refresh") {
        FindTools();
        Look();
        return 1;
    }
    return 0;
}

const TnPlugin kPlugin = {
    TN_PLUGIN_API_VERSION,
    "cloud",
    "Cloud & VMs",
    "Hyper-V virtual machines and cloud CLI targets (AWS SSM, Azure Bastion, GCP IAP), with profile/region scopes and production warnings.",
    "1.1",
    Load,
    nullptr,
    Unload,
    Sections,
    Profiles,
    SectionMenu,
    MenuItemChosen,
    nullptr,
    nullptr,
    Commands,
    RunCommand,
    ShowSettings,
    nullptr,
    SettingsChanged,
    nullptr,
    nullptr,  // HandleAction
    nullptr,  // SearchFiles
    nullptr,  // ListSecrets
    nullptr,  // ReadSecret
    GetSettingsTab,
    RunSettingsAction,
};

}  // namespace

extern "C" TN_PLUGIN_EXPORT const TnPlugin* TnGetPlugin(void) { return &kPlugin; }
