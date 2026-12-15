#include "CloudDiscovery.h"

#include <algorithm>
#include <cctype>

#include "Timezone.h"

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

bool HasControl(const std::string& s) {
    return std::any_of(s.begin(), s.end(), [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7F; });
}

std::string ScopeTag(const std::string& profile, const std::string& region) {
    if (!profile.empty() && !region.empty()) return profile + "/" + region;
    if (!profile.empty()) return profile;
    return region;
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

const char* ProviderName(Provider p) {
    switch (p) {
        case Provider::HyperV: return "hyperv";
        case Provider::AwsSsm: return "aws";
        case Provider::Azure: return "azure";
        case Provider::GcpIap: return "gcp";
    }
    return "aws";
}

const char* ProviderLabel(Provider p) {
    switch (p) {
        case Provider::HyperV: return "Hyper-V";
        case Provider::AwsSsm: return "AWS SSM";
        case Provider::Azure: return "Azure";
        case Provider::GcpIap: return "GCP IAP";
    }
    return "AWS SSM";
}

bool ParseProvider(const std::string& s, Provider& out) {
    const std::string l = LowerAscii(TrimAscii(s));
    if (l == "hyperv" || l == "hyper-v") { out = Provider::HyperV; return true; }
    if (l == "aws" || l == "awsssm" || l == "aws-ssm") { out = Provider::AwsSsm; return true; }
    if (l == "azure") { out = Provider::Azure; return true; }
    if (l == "gcp" || l == "gcpiap" || l == "gcp-iap") { out = Provider::GcpIap; return true; }
    return false;
}

std::string ValidateCloudScope(const CloudScope& scope) {
    if (scope.provider == Provider::AwsSsm) {
        if (!scope.profile.empty() && !IsAwsToken(scope.profile)) return "Invalid AWS profile name.";
        if (!scope.region.empty() && !IsAwsToken(scope.region)) return "Invalid AWS region.";
        if (scope.profile.empty() && scope.region.empty()) return "Enter an AWS profile or region (or both).";
    } else if (scope.provider == Provider::Azure) {
        if (!scope.profile.empty() && !IsAzureName(scope.profile)) return "Invalid Azure subscription name or ID.";
        if (!scope.region.empty() && !IsAzureName(scope.region)) return "Invalid Azure region/location.";
        if (scope.profile.empty() && scope.region.empty()) return "Enter an Azure subscription or region (or both).";
    } else if (scope.provider == Provider::GcpIap) {
        if (!scope.profile.empty() && !IsGcpName(scope.profile)) return "Invalid GCP project ID.";
        if (!scope.region.empty() && !IsGcpName(scope.region)) return "Invalid GCP zone or region.";
        if (scope.profile.empty() && scope.region.empty()) return "Enter a GCP project or zone/region (or both).";
    }
    if (!ValidateTimezone(scope.timezone))
        return "The timezone must be an IANA name (such as America/New_York or UTC) or a UTC offset.";
    return {};
}

std::string ValidateCloudHost(const CloudHost& h) {
    if (h.name.size() > 100 || HasControl(h.name)) return "The name is too long or has characters that can't be used.";
    if (h.provider == Provider::HyperV) {
        if (!IsHyperVVmName(h.target)) return "Enter a valid Hyper-V VM name.";
    } else if (h.provider == Provider::AwsSsm) {
        if (!IsAwsInstanceId(h.target)) return "Enter an AWS instance ID (such as i-0123456789abcdef0 or mi-...).";
        if (!h.profile.empty() && !IsAwsToken(h.profile)) return "Invalid AWS profile name.";
        if (!h.region.empty() && !IsAwsToken(h.region)) return "Invalid AWS region.";
    } else if (h.provider == Provider::Azure) {
        if (!IsAzureName(h.target)) return "Enter a valid Azure VM name.";
        if (!IsAzureName(h.resourceGroup)) return "Enter the Azure VM's resource group.";
        if (!h.profile.empty() && !IsAzureName(h.profile)) return "Invalid Azure subscription name or ID.";
        if (!h.region.empty() && !IsAzureName(h.region)) return "Invalid Azure location.";
        if (!h.resourceId.empty() && !IsAzureResourceId(h.resourceId)) return "Invalid Azure resource ID.";
        if (!h.bastion.empty() && !IsAzureName(h.bastion)) return "Invalid Azure Bastion host name.";
        if (!h.user.empty() && !IsUserName(h.user)) return "Invalid Azure user name.";
    } else if (h.provider == Provider::GcpIap) {
        if (!IsGcpName(h.target)) return "Enter a valid GCP instance name.";
        if (!IsGcpName(h.region)) return "Enter the GCP instance's zone (such as us-central1-a).";
        if (!h.profile.empty() && !IsGcpName(h.profile)) return "Invalid GCP project ID.";
    }
    if (!ValidateTimezone(h.timezone))
        return "The timezone must be an IANA name (such as America/New_York or UTC) or a UTC offset.";
    return {};
}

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

    if (const Json& scopes = obj["scopes"]; scopes.isArray()) {
        for (size_t i = 0; i < scopes.size(); ++i) {
            const Json& item = scopes.at(i);
            if (!item.isObject()) continue;
            CloudScope sc;
            if (!ParseProvider(item["provider"].asString(), sc.provider)) continue;
            sc.profile = TrimAscii(item["profile"].asString());
            sc.region = TrimAscii(item["region"].asString());
            sc.production = item["production"].asBool(false);
            sc.timezone = TrimAscii(item["timezone"].asString());
            if (!ValidateCloudScope(sc).empty()) continue;
            s.scopes.push_back(std::move(sc));
        }
    }

    if (const Json& hosts = obj["hosts"]; hosts.isArray()) {
        for (size_t i = 0; i < hosts.size(); ++i) {
            const Json& item = hosts.at(i);
            if (!item.isObject()) continue;
            CloudHost h;
            if (!ParseProvider(item["provider"].asString(), h.provider)) continue;
            h.target = TrimAscii(item["target"].asString());
            h.name = TrimAscii(item["name"].asString(h.target));
            h.profile = TrimAscii(item["profile"].asString());
            h.region = TrimAscii(item["region"].asString());
            h.resourceGroup = TrimAscii(item["resourceGroup"].asString());
            h.resourceId = TrimAscii(item["resourceId"].asString());
            h.bastion = TrimAscii(item["bastion"].asString());
            h.user = TrimAscii(item["user"].asString());
            h.production = item["production"].asBool(false);
            h.timezone = TrimAscii(item["timezone"].asString());
            if (!ValidateCloudHost(h).empty()) continue;
            s.hosts.push_back(std::move(h));
        }
    }
    return s;
}

Json CloudSettingsToJson(const CloudSettings& s) {
    Json j = Json::MakeObject();
    j.set("hyperv", s.hyperv);
    j.set("awsSsm", s.awsSsm);
    j.set("azure", s.azure);
    j.set("gcp", s.gcp);
    if (s.hypervMode != "psdirect") j.set("hypervMode", s.hypervMode);
    if (!s.awsProfile.empty()) j.set("awsProfile", s.awsProfile);
    if (!s.awsRegion.empty()) j.set("awsRegion", s.awsRegion);
    if (!s.azureBastion.empty()) j.set("azureBastion", s.azureBastion);
    if (!s.azureBastionResourceGroup.empty()) j.set("azureBastionResourceGroup", s.azureBastionResourceGroup);
    if (s.azureAuthType != "ssh-key") j.set("azureAuthType", s.azureAuthType);
    if (!s.azureUser.empty()) j.set("azureUser", s.azureUser);
    if (!s.gcpProject.empty()) j.set("gcpProject", s.gcpProject);
    if (!s.gcpZone.empty()) j.set("gcpZone", s.gcpZone);
    if (!s.scopes.empty()) {
        Json arr = Json::MakeArray();
        for (const CloudScope& sc : s.scopes) {
            Json o = Json::MakeObject();
            o.set("provider", ProviderName(sc.provider));
            if (!sc.profile.empty()) o.set("profile", sc.profile);
            if (!sc.region.empty()) o.set("region", sc.region);
            if (sc.production) o.set("production", true);
            if (!sc.timezone.empty()) o.set("timezone", sc.timezone);
            arr.push(std::move(o));
        }
        j.set("scopes", std::move(arr));
    }
    if (!s.hosts.empty()) {
        Json arr = Json::MakeArray();
        for (const CloudHost& h : s.hosts) {
            Json o = Json::MakeObject();
            if (!h.name.empty()) o.set("name", h.name);
            o.set("provider", ProviderName(h.provider));
            o.set("target", h.target);
            if (!h.profile.empty()) o.set("profile", h.profile);
            if (!h.region.empty()) o.set("region", h.region);
            if (!h.resourceGroup.empty()) o.set("resourceGroup", h.resourceGroup);
            if (!h.resourceId.empty()) o.set("resourceId", h.resourceId);
            if (!h.bastion.empty()) o.set("bastion", h.bastion);
            if (!h.user.empty()) o.set("user", h.user);
            if (h.production) o.set("production", true);
            if (!h.timezone.empty()) o.set("timezone", h.timezone);
            arr.push(std::move(o));
        }
        j.set("hosts", std::move(arr));
    }
    return j;
}

CloudSettings ScopedSettings(const CloudSettings& base, const CloudScope& scope) {
    CloudSettings s = base;
    if (scope.provider == Provider::AwsSsm) {
        if (!scope.profile.empty()) s.awsProfile = scope.profile;
        if (!scope.region.empty()) s.awsRegion = scope.region;
    } else if (scope.provider == Provider::GcpIap) {
        if (!scope.profile.empty()) s.gcpProject = scope.profile;
        if (!scope.region.empty()) s.gcpZone = scope.region;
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

std::string AzureVmListCommand(const std::string& azExe, const std::string& subscription) {
    std::string args = "vm list -d --output json";
    if (IsAzureName(subscription)) args += " --subscription " + subscription;
    return WrapCliCommand(azExe, args);
}

std::string AzureBastionListCommand(const std::string& azExe, const std::string& subscription) {
    std::string args = "network bastion list --output json";
    if (IsAzureName(subscription)) args += " --subscription " + subscription;
    return WrapCliCommand(azExe, args);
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
                                bool* usedBastion, const std::string& subscription) {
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
        if (IsAzureName(subscription)) args += " --subscription " + subscription;
        if (usedBastion) *usedBastion = true;
        return WrapCliCommand(azExe, args);
    }

    // Fallback when no Azure Bastion host is configured or discovered: Azure CLI native SSH extension.
    std::string args = "ssh vm --resource-group " + vm.resourceGroup + " --name " + vm.name;
    if (IsUserName(settings.azureUser)) args += " --local-user " + settings.azureUser;
    if (IsAzureName(subscription)) args += " --subscription " + subscription;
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
    t.targetId = vm.name;
    t.kind = "vm";
    t.color = 0x0078D4;
    t.commandLine = HyperVSessionCommand(powershellExe, vmconnectExe, vm, settings);
    return t;
}

CloudTarget MakeAwsSsmTarget(const std::string& awsExe, const AwsSsmInstance& inst, const CloudSettings& settings,
                             bool tagScopeInLabel) {
    CloudTarget t;
    t.provider = Provider::AwsSsm;
    t.targetId = inst.instanceId;
    t.profile = settings.awsProfile;
    t.region = settings.awsRegion;
    const std::string tag = tagScopeInLabel ? ScopeTag(settings.awsProfile, settings.awsRegion) : std::string();
    t.profileId = tag.empty() ? ("aws:" + inst.instanceId) : ("aws:" + tag + ":" + inst.instanceId);
    const std::string label = !inst.name.empty() ? inst.name : inst.computerName;
    const std::string suffix = tag.empty() ? "AWS SSM" : (tag + ", AWS SSM");
    if (!label.empty() && LowerAscii(label) != LowerAscii(inst.instanceId)) {
        t.displayName = label + " (" + inst.instanceId + ", " + suffix + ")";
        t.sessionName = tag.empty() ? label : (label + " [" + tag + "]");
    } else {
        t.displayName = inst.instanceId + " (" + suffix + ")";
        t.sessionName = tag.empty() ? inst.instanceId : (inst.instanceId + " [" + tag + "]");
    }
    t.kind = "cloud";
    t.color = 0xFF9900;
    t.commandLine = AwsSsmSessionCommand(awsExe, inst, settings);
    return t;
}

CloudTarget MakeAzureTarget(const std::string& azExe, const AzureVm& vm,
                            const std::vector<AzureBastionHost>& bastions, const CloudSettings& settings,
                            const std::string& subscription, bool tagScopeInLabel) {
    CloudTarget t;
    t.provider = Provider::Azure;
    t.targetId = vm.name;
    t.profile = subscription;
    t.region = vm.location;
    t.resourceGroup = vm.resourceGroup;
    t.resourceId = vm.resourceId;
    const std::string tag = tagScopeInLabel ? ScopeTag(subscription, vm.location) : std::string();
    t.profileId = tag.empty() ? ("azure:" + vm.resourceGroup + "/" + vm.name)
                              : ("azure:" + tag + ":" + vm.resourceGroup + "/" + vm.name);
    bool viaBastion = false;
    t.commandLine = AzureSessionCommand(azExe, vm, bastions, settings, &viaBastion, subscription);
    const std::string kindStr = viaBastion ? "Azure Bastion" : "Azure";
    t.displayName = vm.name + " (" + (tag.empty() ? kindStr : (tag + ", " + kindStr)) + ")";
    t.sessionName = tag.empty() ? vm.name : (vm.name + " [" + tag + "]");
    t.kind = "cloud";
    t.color = 0x0089D6;
    return t;
}

CloudTarget MakeGcpIapTarget(const std::string& gcloudExe, const GcpInstance& inst, const CloudSettings& settings,
                             bool tagScopeInLabel) {
    CloudTarget t;
    t.provider = Provider::GcpIap;
    t.targetId = inst.name;
    t.profile = settings.gcpProject;
    t.region = inst.zone;
    const std::string tag = tagScopeInLabel && !settings.gcpProject.empty()
                                ? (settings.gcpProject + "/" + inst.zone)
                                : inst.zone;
    t.profileId = tagScopeInLabel && !settings.gcpProject.empty()
                      ? ("gcp:" + settings.gcpProject + ":" + inst.zone + "/" + inst.name)
                      : ("gcp:" + inst.zone + "/" + inst.name);
    t.displayName = inst.name + " (" + tag + ", GCP IAP)";
    t.sessionName = tagScopeInLabel && !settings.gcpProject.empty()
                        ? (inst.name + " [" + settings.gcpProject + "/" + inst.zone + "]")
                        : inst.name;
    t.kind = "cloud";
    t.color = 0x4285F4;
    t.commandLine = GcpIapSessionCommand(gcloudExe, inst, settings);
    return t;
}

CloudTarget MakeSavedCloudTarget(const std::string& powershellExe, const std::string& vmconnectExe,
                                 const std::string& awsExe, const std::string& azExe, const std::string& gcloudExe,
                                 const CloudHost& h, const CloudSettings& settings) {
    CloudTarget t;
    if (!ValidateCloudHost(h).empty()) return t;
    const std::string name = h.name.empty() ? h.target : h.name;
    const std::string tag = ScopeTag(h.profile, h.region);
    t.provider = h.provider;
    t.targetId = h.target;
    t.profile = h.profile;
    t.region = h.region;
    t.resourceGroup = h.resourceGroup;
    t.resourceId = h.resourceId;
    t.production = h.production;
    t.timezone = h.timezone;
    t.profileId = "saved:" + std::string(ProviderName(h.provider)) + ":" + name;

    if (h.provider == Provider::HyperV) {
        HyperVVm vm{h.target, "Running", "", true};
        t.kind = "vm";
        t.color = 0x0078D4;
        t.displayName = name + " (Hyper-V)";
        t.sessionName = name;
        t.commandLine = HyperVSessionCommand(powershellExe, vmconnectExe, vm, settings);
    } else if (h.provider == Provider::AwsSsm) {
        CloudSettings eff = settings;
        if (!h.profile.empty()) eff.awsProfile = h.profile;
        if (!h.region.empty()) eff.awsRegion = h.region;
        AwsSsmInstance inst;
        inst.instanceId = h.target;
        inst.name = name;
        inst.online = true;
        t.kind = "cloud";
        t.color = 0xFF9900;
        const std::string suffix = tag.empty() ? "AWS SSM" : (tag + ", AWS SSM");
        t.displayName = LowerAscii(name) != LowerAscii(h.target)
                            ? (name + " (" + h.target + ", " + suffix + ")")
                            : (h.target + " (" + suffix + ")");
        t.sessionName = tag.empty() ? name : (name + " [" + tag + "]");
        t.commandLine = AwsSsmSessionCommand(awsExe, inst, eff);
    } else if (h.provider == Provider::Azure) {
        CloudSettings eff = settings;
        if (!h.bastion.empty()) eff.azureBastion = h.bastion;
        if (!h.user.empty()) eff.azureUser = h.user;
        AzureVm vm;
        vm.name = h.target;
        vm.resourceGroup = h.resourceGroup;
        vm.resourceId = h.resourceId;
        vm.location = h.region;
        vm.running = true;
        bool viaBastion = false;
        t.kind = "cloud";
        t.color = 0x0089D6;
        t.commandLine = AzureSessionCommand(azExe, vm, {}, eff, &viaBastion, h.profile);
        const std::string kindStr = viaBastion ? "Azure Bastion" : "Azure";
        t.displayName = name + " (" + (tag.empty() ? kindStr : (tag + ", " + kindStr)) + ")";
        t.sessionName = tag.empty() ? name : (name + " [" + tag + "]");
    } else if (h.provider == Provider::GcpIap) {
        CloudSettings eff = settings;
        if (!h.profile.empty()) eff.gcpProject = h.profile;
        GcpInstance inst{h.target, h.region, "RUNNING", true};
        t.kind = "cloud";
        t.color = 0x4285F4;
        const std::string suffix = tag.empty() ? "GCP IAP" : (tag + ", GCP IAP");
        t.displayName = name + " (" + suffix + ")";
        t.sessionName = tag.empty() ? name : (name + " [" + tag + "]");
        t.commandLine = GcpIapSessionCommand(gcloudExe, inst, eff);
    }
    return t;
}

bool ProviderEnabled(const CloudSettings& s, Provider p) {
    switch (p) {
        case Provider::HyperV: return s.hyperv;
        case Provider::AwsSsm: return s.awsSsm;
        case Provider::Azure: return s.azure;
        case Provider::GcpIap: return s.gcp;
    }
    return false;
}

bool MatchesHost(const CloudHost& h, const CloudTarget& t) {
    if (h.provider != t.provider) return false;
    if (!h.target.empty() && LowerAscii(h.target) != LowerAscii(t.targetId)) return false;
    if (!h.profile.empty() && !t.profile.empty() && LowerAscii(h.profile) != LowerAscii(t.profile)) return false;
    if (!h.region.empty() && !t.region.empty() && LowerAscii(h.region) != LowerAscii(t.region)) return false;
    if (h.provider == Provider::Azure && !h.resourceGroup.empty() && !t.resourceGroup.empty() &&
        LowerAscii(h.resourceGroup) != LowerAscii(t.resourceGroup))
        return false;
    return !h.target.empty();
}

bool ApplyCloudMarkings(CloudTarget& target, const CloudSettings& settings, const CloudScope* scope) {
    if (scope) {
        if (scope->production) target.production = true;
        if (target.timezone.empty() && !scope->timezone.empty()) target.timezone = scope->timezone;
    }
    for (const CloudScope& sc : settings.scopes) {
        if (sc.provider != target.provider) continue;
        if (!sc.profile.empty() && LowerAscii(sc.profile) != LowerAscii(target.profile)) continue;
        if (!sc.region.empty() && LowerAscii(sc.region) != LowerAscii(target.region) &&
            LowerAscii(target.region).rfind(LowerAscii(sc.region) + "-", 0) != 0)
            continue;
        if (sc.production) target.production = true;
        if (target.timezone.empty() && !sc.timezone.empty()) target.timezone = sc.timezone;
    }
    bool matchedSaved = false;
    for (const CloudHost& h : settings.hosts) {
        if (!MatchesHost(h, target)) continue;
        matchedSaved = true;
        if (h.production) target.production = true;
        if (!h.timezone.empty()) target.timezone = h.timezone;
        if (!h.name.empty() && LowerAscii(h.name) != LowerAscii(target.targetId)) {
            const std::string tag = ScopeTag(target.profile, target.region);
            target.sessionName = tag.empty() ? h.name : (h.name + " [" + tag + "]");
        }
    }
    return matchedSaved;
}

}  // namespace tn::cloud
