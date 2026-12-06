#include "CloudDiscovery.h"

#include <algorithm>
#include <cctype>

namespace tn::cloud {

namespace {

std::string LowerAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string TrimAscii(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) ++start;
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) --end;
    return s.substr(start, end - start);
}

bool EndsWithIgnoreCase(const std::string& s, const char* suffix) {
    const std::string suf(suffix);
    if (s.size() < suf.size()) return false;
    return LowerAscii(s.substr(s.size() - suf.size())) == LowerAscii(suf);
}

bool ContainsIgnoreCase(const std::string& haystack, const char* needle) {
    return LowerAscii(haystack).find(LowerAscii(needle)) != std::string::npos;
}

std::string HyperVStateText(const Json& stateVal) {
    if (stateVal.isString()) return stateVal.asString();
    if (stateVal.isNumber()) {
        // Hyper-V VMState enum values (Windows PowerShell 5.1 ConvertTo-Json serializes enums as ints).
        switch (static_cast<int>(stateVal.asInt(0))) {
            case 2: return "Running";
            case 3: return "Off";
            case 4: return "Stopping";
            case 6: return "Saved";
            case 9: return "Paused";
            case 10: return "Starting";
            case 32768: return "PausedCritical";
            default: return "Other";
        }
    }
    return {};
}

// Finds the best matching Bastion host for an Azure VM (configured override first, then same resource group, then same
// location, then the sole discovered bastion if there is only one).
bool PickAzureBastion(const AzureVm& vm, const std::vector<AzureBastionHost>& bastions, const CloudSettings& settings,
                      std::string& outName, std::string& outRg) {
    if (!settings.azureBastion.empty()) {
        if (!IsAzureName(settings.azureBastion)) return false;
        const std::string rg =
            !settings.azureBastionResourceGroup.empty() ? settings.azureBastionResourceGroup : vm.resourceGroup;
        if (!IsAzureName(rg)) return false;
        outName = settings.azureBastion;
        outRg = rg;
        return true;
    }
    for (const AzureBastionHost& b : bastions) {
        if (LowerAscii(b.resourceGroup) == LowerAscii(vm.resourceGroup)) {
            outName = b.name;
            outRg = b.resourceGroup;
            return true;
        }
    }
    if (!vm.location.empty()) {
        for (const AzureBastionHost& b : bastions) {
            if (!b.location.empty() && LowerAscii(b.location) == LowerAscii(vm.location)) {
                outName = b.name;
                outRg = b.resourceGroup;
                return true;
            }
        }
    }
    if (bastions.size() == 1) {
        outName = bastions[0].name;
        outRg = bastions[0].resourceGroup;
        return true;
    }
    return false;
}

}  // namespace

CloudSettings ParseCloudSettings(const Json& obj) {
    CloudSettings s;
    if (!obj.isObject()) return s;
    if (const Json& v = obj["hyperv"]; v.isBool()) s.hyperv = v.asBool(true);
    if (const Json& v = obj["awsSsm"]; v.isBool()) s.awsSsm = v.asBool(true);
    if (const Json& v = obj["azure"]; v.isBool()) s.azure = v.asBool(true);
    if (const Json& v = obj["gcp"]; v.isBool()) s.gcp = v.asBool(true);

    if (const Json& v = obj["hypervMode"]; v.isString()) {
        const std::string m = LowerAscii(TrimAscii(v.asString()));
        if (m == "psdirect" || m == "vmconnect") s.hypervMode = m;
    }
    if (const Json& v = obj["awsProfile"]; v.isString()) {
        const std::string t = TrimAscii(v.asString());
        if (IsAwsToken(t)) s.awsProfile = t;
    }
    if (const Json& v = obj["awsRegion"]; v.isString()) {
        const std::string t = TrimAscii(v.asString());
        if (IsAwsToken(t)) s.awsRegion = t;
    }
    if (const Json& v = obj["azureBastion"]; v.isString()) {
        const std::string t = TrimAscii(v.asString());
        if (IsAzureName(t)) s.azureBastion = t;
    }
    if (const Json& v = obj["azureBastionResourceGroup"]; v.isString()) {
        const std::string t = TrimAscii(v.asString());
        if (IsAzureName(t)) s.azureBastionResourceGroup = t;
    }
    if (const Json& v = obj["azureAuthType"]; v.isString()) {
        const std::string t = TrimAscii(v.asString());
        if (IsAzureAuthType(t)) s.azureAuthType = t;
    }
    if (const Json& v = obj["azureUser"]; v.isString()) {
        const std::string t = TrimAscii(v.asString());
        if (IsUserName(t)) s.azureUser = t;
    }
    if (const Json& v = obj["gcpProject"]; v.isString()) {
        const std::string t = TrimAscii(v.asString());
        if (IsGcpName(t)) s.gcpProject = t;
    }
    if (const Json& v = obj["gcpZone"]; v.isString()) {
        const std::string t = TrimAscii(v.asString());
        if (IsGcpName(t)) s.gcpZone = t;
    }
    return s;
}

bool IsHyperVVmName(const std::string& name) {
    if (name.empty() || name.size() > 128) return false;
    if (name.front() == ' ' || name.back() == ' ' || name.front() == '-') return false;
    for (unsigned char c : name) {
        if (c < 0x20 || c == 0x7F) return false;
        if (std::isalnum(c)) continue;
        switch (c) {
            case ' ':
            case '-':
            case '_':
            case '.':
            case ':':
            case '+':
                continue;
            default:
                return false;
        }
    }
    return true;
}

bool IsAwsInstanceId(const std::string& id) {
    size_t pos = 0;
    if (id.rfind("i-", 0) == 0)
        pos = 2;
    else if (id.rfind("mi-", 0) == 0)
        pos = 3;
    else
        return false;
    const size_t hexLen = id.size() - pos;
    if (hexLen < 8 || hexLen > 64) return false;
    for (size_t i = pos; i < id.size(); ++i) {
        if (!std::isxdigit(static_cast<unsigned char>(id[i]))) return false;
    }
    return true;
}

bool IsAwsToken(const std::string& s) {
    if (s.empty() || s.size() > 64) return false;
    if (!std::isalnum(static_cast<unsigned char>(s[0]))) return false;
    for (unsigned char c : s) {
        if (!std::isalnum(c) && c != '-' && c != '_' && c != '.') return false;
    }
    return true;
}

bool IsAzureName(const std::string& s) {
    if (s.empty() || s.size() > 90) return false;
    if (!std::isalnum(static_cast<unsigned char>(s[0]))) return false;
    for (unsigned char c : s) {
        if (!std::isalnum(c) && c != '-' && c != '_' && c != '.') return false;
    }
    return true;
}

bool IsAzureResourceId(const std::string& id) {
    if (id.size() < 16 || id.size() > 512) return false;
    if (LowerAscii(id.substr(0, 15)) != "/subscriptions/") return false;
    if (id.find("..") != std::string::npos) return false;
    for (unsigned char c : id) {
        if (!std::isalnum(c) && c != '/' && c != '-' && c != '_' && c != '.') return false;
    }
    return true;
}

bool IsAzureAuthType(const std::string& s) {
    const std::string l = LowerAscii(s);
    return l == "ssh-key" || l == "aad" || l == "password";
}

bool IsUserName(const std::string& s) {
    if (s.empty() || s.size() > 64) return false;
    if (!std::isalnum(static_cast<unsigned char>(s[0])) && s[0] != '_') return false;
    for (unsigned char c : s) {
        if (!std::isalnum(c) && c != '-' && c != '_' && c != '.') return false;
    }
    return true;
}

bool IsGcpName(const std::string& s) {
    if (s.empty() || s.size() > 64) return false;
    if (!std::isalnum(static_cast<unsigned char>(s[0]))) return false;
    for (unsigned char c : s) {
        if (!std::isalnum(c) && c != '-' && c != '_' && c != '.' && c != ':') return false;
    }
    return true;
}

std::string WrapCliCommand(const std::string& exePath, const std::string& args) {
    if (exePath.empty()) return {};
    const std::string inner = args.empty() ? ("\"" + exePath + "\"") : ("\"" + exePath + "\" " + args);
    if (EndsWithIgnoreCase(exePath, ".cmd") || EndsWithIgnoreCase(exePath, ".bat")) {
        return "cmd.exe /c \"" + inner + "\"";
    }
    return inner;
}

std::string HyperVListCommand(const std::string& powershellExe) {
    if (powershellExe.empty()) return {};
    return "\"" + powershellExe +
           "\" -NoProfile -NonInteractive -Command \""
           "if (Get-Command Get-VM -ErrorAction SilentlyContinue) { "
           "$v = @(Get-VM | Select-Object Name,State,Id); "
           "if ($v.Count -eq 0) { '[]' } else { $v | ConvertTo-Json -Compress } "
           "} else { '[]' }\"";
}

std::string AwsSsmListCommand(const std::string& awsExe, const CloudSettings& settings) {
    std::string args = "ssm describe-instance-information --output json";
    if (IsAwsToken(settings.awsProfile)) args += " --profile " + settings.awsProfile;
    if (IsAwsToken(settings.awsRegion)) args += " --region " + settings.awsRegion;
    return WrapCliCommand(awsExe, args);
}

std::string AzureVmListCommand(const std::string& azExe) { return WrapCliCommand(azExe, "vm list -d --output json"); }

std::string AzureBastionListCommand(const std::string& azExe) {
    return WrapCliCommand(azExe, "network bastion list --output json");
}

std::string GcpInstancesListCommand(const std::string& gcloudExe, const CloudSettings& settings) {
    std::string args = "compute instances list --format=json";
    if (IsGcpName(settings.gcpProject)) args += " --project=" + settings.gcpProject;
    return WrapCliCommand(gcloudExe, args);
}

std::vector<HyperVVm> ParseHyperVVms(const std::string& jsonText, bool includeStopped) {
    std::vector<HyperVVm> out;
    Json root;
    if (!Json::Parse(jsonText, root)) return out;

    auto readOne = [&](const Json& item) {
        if (!item.isObject()) return;
        HyperVVm vm;
        vm.name = TrimAscii(item["Name"].asString());
        if (!IsHyperVVmName(vm.name)) return;
        vm.state = HyperVStateText(item["State"]);
        vm.id = item["Id"].asString();
        vm.running = LowerAscii(vm.state) == "running";
        if (!includeStopped && !vm.running) return;
        out.push_back(std::move(vm));
    };

    if (root.isArray()) {
        for (size_t i = 0; i < root.size(); ++i) readOne(root.at(i));
    } else if (root.isObject()) {
        // PowerShell ConvertTo-Json emits a single object rather than a 1-element array.
        readOne(root);
    }
    return out;
}

std::vector<AwsSsmInstance> ParseAwsSsmInstances(const std::string& jsonText, bool includeOffline) {
    std::vector<AwsSsmInstance> out;
    Json root;
    if (!Json::Parse(jsonText, root) || !root.isObject()) return out;
    const Json& list = root["InstanceInformationList"];
    if (!list.isArray()) return out;
    for (size_t i = 0; i < list.size(); ++i) {
        const Json& item = list.at(i);
        if (!item.isObject()) continue;
        AwsSsmInstance inst;
        inst.instanceId = TrimAscii(item["InstanceId"].asString());
        if (!IsAwsInstanceId(inst.instanceId)) continue;
        inst.computerName = TrimAscii(item["ComputerName"].asString());
        inst.name = TrimAscii(item["Name"].asString());
        inst.pingStatus = TrimAscii(item["PingStatus"].asString());
        inst.platformType = TrimAscii(item["PlatformType"].asString());
        inst.ipAddress = TrimAscii(item["IPAddress"].asString());
        inst.online = LowerAscii(inst.pingStatus) == "online";
        if (!includeOffline && !inst.online) continue;
        out.push_back(std::move(inst));
    }
    return out;
}

std::vector<AzureBastionHost> ParseAzureBastions(const std::string& jsonText) {
    std::vector<AzureBastionHost> out;
    Json root;
    if (!Json::Parse(jsonText, root) || !root.isArray()) return out;
    for (size_t i = 0; i < root.size(); ++i) {
        const Json& item = root.at(i);
        if (!item.isObject()) continue;
        AzureBastionHost b;
        b.name = TrimAscii(item["name"].asString());
        b.resourceGroup = TrimAscii(item["resourceGroup"].asString());
        b.location = TrimAscii(item["location"].asString());
        if (!IsAzureName(b.name) || !IsAzureName(b.resourceGroup)) continue;
        out.push_back(std::move(b));
    }
    return out;
}

std::vector<AzureVm> ParseAzureVms(const std::string& jsonText, bool includeStopped) {
    std::vector<AzureVm> out;
    Json root;
    if (!Json::Parse(jsonText, root) || !root.isArray()) return out;
    for (size_t i = 0; i < root.size(); ++i) {
        const Json& item = root.at(i);
        if (!item.isObject()) continue;
        AzureVm vm;
        vm.name = TrimAscii(item["name"].asString());
        vm.resourceGroup = TrimAscii(item["resourceGroup"].asString());
        vm.resourceId = TrimAscii(item["id"].asString());
        vm.powerState = TrimAscii(item["powerState"].asString());
        vm.location = TrimAscii(item["location"].asString());
        if (!IsAzureName(vm.name) || !IsAzureName(vm.resourceGroup)) continue;
        if (!vm.resourceId.empty() && !IsAzureResourceId(vm.resourceId)) continue;
        vm.running = vm.powerState.empty() || ContainsIgnoreCase(vm.powerState, "running");
        if (!includeStopped && !vm.running) continue;
        out.push_back(std::move(vm));
    }
    return out;
}

std::string ExtractGcpZone(const std::string& zoneField) {
    const std::string trimmed = TrimAscii(zoneField);
    const size_t slash = trimmed.rfind('/');
    const std::string z = slash == std::string::npos ? trimmed : trimmed.substr(slash + 1);
    return IsGcpName(z) ? z : std::string();
}

std::vector<GcpInstance> ParseGcpInstances(const std::string& jsonText, bool includeStopped) {
    std::vector<GcpInstance> out;
    Json root;
    if (!Json::Parse(jsonText, root) || !root.isArray()) return out;
    for (size_t i = 0; i < root.size(); ++i) {
        const Json& item = root.at(i);
        if (!item.isObject()) continue;
        GcpInstance inst;
        inst.name = TrimAscii(item["name"].asString());
        inst.zone = ExtractGcpZone(item["zone"].asString());
        inst.status = TrimAscii(item["status"].asString());
        if (!IsGcpName(inst.name) || !IsGcpName(inst.zone)) continue;
        inst.running = LowerAscii(inst.status) == "running";
        if (!includeStopped && !inst.running) continue;
        out.push_back(std::move(inst));
    }
    return out;
}

std::string HyperVSessionCommand(const std::string& powershellExe, const std::string& vmconnectExe,
                                 const HyperVVm& vm, const CloudSettings& settings) {
    if (!IsHyperVVmName(vm.name)) return {};
    if (settings.hypervMode == "vmconnect" && !vmconnectExe.empty()) {
        return "\"" + vmconnectExe + "\" localhost \"" + vm.name + "\"";
    }
    if (powershellExe.empty()) return {};
    return "\"" + powershellExe + "\" -NoLogo -NoExit -Command \"Enter-PSSession -VMName '" + vm.name + "'\"";
}

std::string AwsSsmSessionCommand(const std::string& awsExe, const AwsSsmInstance& inst,
                                 const CloudSettings& settings) {
    if (awsExe.empty() || !IsAwsInstanceId(inst.instanceId)) return {};
    std::string args = "ssm start-session --target " + inst.instanceId;
    if (IsAwsToken(settings.awsProfile)) args += " --profile " + settings.awsProfile;
    if (IsAwsToken(settings.awsRegion)) args += " --region " + settings.awsRegion;
    return WrapCliCommand(awsExe, args);
}

std::string AzureSessionCommand(const std::string& azExe, const AzureVm& vm,
                                const std::vector<AzureBastionHost>& bastions, const CloudSettings& settings,
                                bool* usedBastion) {
    if (usedBastion) *usedBastion = false;
    if (azExe.empty() || !IsAzureName(vm.name) || !IsAzureName(vm.resourceGroup)) return {};

    std::string bastionName, bastionRg;
    if (!vm.resourceId.empty() && IsAzureResourceId(vm.resourceId) &&
        PickAzureBastion(vm, bastions, settings, bastionName, bastionRg)) {
        std::string args = "network bastion ssh --name " + bastionName + " --resource-group " + bastionRg +
                           " --target-resource-id " + vm.resourceId;
        const std::string auth = IsAzureAuthType(settings.azureAuthType) ? settings.azureAuthType : "ssh-key";
        args += " --auth-type " + auth;
        if (IsUserName(settings.azureUser)) args += " --username " + settings.azureUser;
        if (usedBastion) *usedBastion = true;
        return WrapCliCommand(azExe, args);
    }

    // Fallback when no Azure Bastion host is configured or discovered: Azure CLI native SSH extension.
    std::string args = "ssh vm --resource-group " + vm.resourceGroup + " --name " + vm.name;
    if (IsUserName(settings.azureUser)) args += " --local-user " + settings.azureUser;
    return WrapCliCommand(azExe, args);
}

std::string GcpIapSessionCommand(const std::string& gcloudExe, const GcpInstance& inst,
                                 const CloudSettings& settings) {
    if (gcloudExe.empty() || !IsGcpName(inst.name) || !IsGcpName(inst.zone)) return {};
    std::string args = "compute ssh " + inst.name + " --zone=" + inst.zone + " --tunnel-through-iap";
    if (IsGcpName(settings.gcpProject)) args += " --project=" + settings.gcpProject;
    return WrapCliCommand(gcloudExe, args);
}

CloudTarget MakeHyperVTarget(const std::string& powershellExe, const std::string& vmconnectExe,
                             const HyperVVm& vm, const CloudSettings& settings) {
    CloudTarget t;
    t.provider = Provider::HyperV;
    t.profileId = "hyperv:" + vm.name;
    t.displayName = vm.name + " (Hyper-V)";
    t.sessionName = vm.name;
    t.kind = "vm";
    t.color = 0x0078D4;
    t.commandLine = HyperVSessionCommand(powershellExe, vmconnectExe, vm, settings);
    return t;
}

CloudTarget MakeAwsSsmTarget(const std::string& awsExe, const AwsSsmInstance& inst, const CloudSettings& settings) {
    CloudTarget t;
    t.provider = Provider::AwsSsm;
    t.profileId = "aws:" + inst.instanceId;
    const std::string label = !inst.name.empty() ? inst.name : inst.computerName;
    if (!label.empty() && LowerAscii(label) != LowerAscii(inst.instanceId)) {
        t.displayName = label + " (" + inst.instanceId + ", AWS SSM)";
        t.sessionName = label;
    } else {
        t.displayName = inst.instanceId + " (AWS SSM)";
        t.sessionName = inst.instanceId;
    }
    t.kind = "cloud";
    t.color = 0xFF9900;
    t.commandLine = AwsSsmSessionCommand(awsExe, inst, settings);
    return t;
}

CloudTarget MakeAzureTarget(const std::string& azExe, const AzureVm& vm,
                            const std::vector<AzureBastionHost>& bastions, const CloudSettings& settings) {
    CloudTarget t;
    t.provider = Provider::Azure;
    t.profileId = "azure:" + vm.resourceGroup + "/" + vm.name;
    bool viaBastion = false;
    t.commandLine = AzureSessionCommand(azExe, vm, bastions, settings, &viaBastion);
    t.displayName = vm.name + (viaBastion ? " (Azure Bastion)" : " (Azure)");
    t.sessionName = vm.name;
    t.kind = "cloud";
    t.color = 0x0089D6;
    return t;
}

CloudTarget MakeGcpIapTarget(const std::string& gcloudExe, const GcpInstance& inst, const CloudSettings& settings) {
    CloudTarget t;
    t.provider = Provider::GcpIap;
    t.profileId = "gcp:" + inst.zone + "/" + inst.name;
    t.displayName = inst.name + " (" + inst.zone + ", GCP IAP)";
    t.sessionName = inst.name;
    t.kind = "cloud";
    t.color = 0x4285F4;
    t.commandLine = GcpIapSessionCommand(gcloudExe, inst, settings);
    return t;
}

}  // namespace tn::cloud
