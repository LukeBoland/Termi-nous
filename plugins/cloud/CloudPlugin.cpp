// The Cloud & VMs plugin: a tab of running Hyper-V virtual machines and cloud CLI targets (AWS SSM, Azure Bastion /
// Azure CLI, GCP IAP), discovered asynchronously in the background.
#include <atomic>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include "../PluginKit.h"
#include "CloudDiscovery.h"
#include "Utf.h"

namespace {

using namespace tn;
using namespace tn::cloud;

constexpr char kSection[] = "Cloud & VMs";
constexpr ULONGLONG kRefreshAfterMs = 15000;  // opening the menu refreshes at most this often
constexpr unsigned long kProbeTimeoutMs = 15000;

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

void RebuildShown() {
    g_shown.clear();
    auto append = [](const ProviderResult& r) {
        for (const CloudTarget& t : r.targets) {
            if (!t.commandLine.empty()) g_shown.push_back(t);
        }
    };
    append(g_found.hyperv);
    append(g_found.aws);
    append(g_found.azure);
    append(g_found.gcp);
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
                    res.hyperv.targets.push_back(MakeHyperVTarget(psExe, vmcExe, vm, settings));
                }
            }
        }

        // 2. AWS SSM
        if (!g_cancel && settings.awsSsm && !tools.aws.empty()) {
            res.aws.probed = true;
            std::string output;
            unsigned long code = 1;
            const std::string awsExe = WideToUtf8(tools.aws);
            const std::wstring cmd = Utf8ToWide(AwsSsmListCommand(awsExe, settings));
            if (plugin::RunAndRead(cmd, kProbeTimeoutMs, output, job, &code) && code == 0) {
                res.aws.answered = true;
                for (const AwsSsmInstance& inst : ParseAwsSsmInstances(output)) {
                    res.aws.targets.push_back(MakeAwsSsmTarget(awsExe, inst, settings));
                }
            }
        }

        // 3. Azure Bastion / Azure CLI
        if (!g_cancel && settings.azure && !tools.az.empty()) {
            res.azure.probed = true;
            std::string vmOutput;
            unsigned long code = 1;
            const std::string azExe = WideToUtf8(tools.az);
            const std::wstring vmCmd = Utf8ToWide(AzureVmListCommand(azExe));
            if (plugin::RunAndRead(vmCmd, kProbeTimeoutMs, vmOutput, job, &code) && code == 0) {
                res.azure.answered = true;
                const std::vector<AzureVm> vms = ParseAzureVms(vmOutput);
                std::vector<AzureBastionHost> bastions;
                if (!vms.empty() && settings.azureBastion.empty() && !g_cancel) {
                    std::string bOutput;
                    unsigned long bCode = 1;
                    const std::wstring bCmd = Utf8ToWide(AzureBastionListCommand(azExe));
                    if (plugin::RunAndRead(bCmd, kProbeTimeoutMs, bOutput, job, &bCode) && bCode == 0) {
                        bastions = ParseAzureBastions(bOutput);
                    }
                }
                for (const AzureVm& vm : vms) {
                    res.azure.targets.push_back(MakeAzureTarget(azExe, vm, bastions, settings));
                }
            }
        }

        // 4. GCP IAP
        if (!g_cancel && settings.gcp && !tools.gcloud.empty()) {
            res.gcp.probed = true;
            std::string output;
            unsigned long code = 1;
            const std::string gcloudExe = WideToUtf8(tools.gcloud);
            const std::wstring cmd = Utf8ToWide(GcpInstancesListCommand(gcloudExe, settings));
            if (plugin::RunAndRead(cmd, kProbeTimeoutMs, output, job, &code) && code == 0) {
                res.gcp.answered = true;
                for (const GcpInstance& inst : ParseGcpInstances(output)) {
                    res.gcp.targets.push_back(MakeGcpIapTarget(gcloudExe, inst, settings));
                }
            }
        }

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

int Load(const TnHostApi* host, char* error, size_t errorSize) {
    plugin::Host() = host;
    if (!g_mailbox.Open(L"TermiNousCloudPlugin", [](WPARAM, LPARAM) { Looked(); })) {
        plugin::CopyOut("Its window couldn't be made.", error, errorSize);
        plugin::Host() = nullptr;
        return 0;
    }
    g_settings = ParseCloudSettings(plugin::Setting("cloud"));
    FindTools();
    Look();
    return 1;
}

void Unload() {
    g_cancel = true;
    if (g_job) CloseHandle(g_job);  // terminates any running CLI probe immediately
    g_job = nullptr;
    if (g_worker.joinable()) g_worker.join();
    g_busy = false;
    g_mailbox.Close();
    g_found = DiscoveryResult{};
    g_shown.clear();
    g_looked = false;
    plugin::Host() = nullptr;
}

void Sections(void* context, void (*add)(void*, const TnSection*)) {
    const char* emptyText = g_tools.AnyEnabled(g_settings)
                                ? "No running VMs or cloud instances found"
                                : "No Hyper-V or cloud CLIs (aws, az, gcloud) found";
    const TnSection s{kSection, 0x00A4EF, emptyText};
    add(context, &s);
}

void Profiles(void* context, void (*add)(void*, const TnProfile*)) {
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
        const TnMenuItem refresh{"refresh", g_busy ? "Looking for VMs and cloud targets..." : "Look again", nullptr};
        add(context, &refresh);
    }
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
    } else if (s == "hyperv-mgr" && !g_tools.virtmgmt.empty()) {
        plugin::OpenWindowsSettings(g_tools.virtmgmt.c_str(), "Hyper-V Manager");
    }
}

void Commands(void* context, void (*add)(void*, const TnCommand*)) {
    const TnCommand refresh{"refresh", "Look for Hyper-V VMs and Cloud Targets", nullptr};
    add(context, &refresh);
}

void RunCommand(const char* id) {
    if (!id) return;  // null: nothing to do
    if (std::string(id) == "refresh") {
        FindTools();
        Look();
    }
}

void SettingsChanged() {
    g_settings = ParseCloudSettings(plugin::Setting("cloud"));
    FindTools();
    Look();
}

const TnPlugin kPlugin = {
    TN_PLUGIN_API_VERSION,
    "cloud",
    "Cloud & VMs",
    "Hyper-V virtual machines and cloud CLI targets (AWS SSM, Azure Bastion, GCP IAP), discovered in the background.",
    "1.0",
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
    nullptr,
    nullptr,
    SettingsChanged,
    nullptr,
};

}  // namespace

extern "C" TN_PLUGIN_EXPORT const TnPlugin* TnGetPlugin(void) { return &kPlugin; }
