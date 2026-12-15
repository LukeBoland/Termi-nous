// Portable logic for the Cloud & VMs plugin: settings, multi-profile/region discovery scopes, saved/marked cloud hosts
// (with production warnings and timezones), input validation, JSON parsing for Hyper-V VMs, AWS SSM, Azure Bastion /
// Azure CLI, and GCP IAP, and building safe session command lines.
#pragma once

#include "Json.h"

#include <cstdint>
#include <string>
#include <vector>

namespace tn::cloud {

enum class Provider {
    HyperV,
    AwsSsm,
    Azure,
    GcpIap,
};

// A provider profile/region discovery scope (e.g., AWS profile + region, Azure subscription + location,
// GCP project + zone/region) that can also mark all matching hosts as Production and assign a default timezone.
struct CloudScope {
    Provider provider = Provider::AwsSsm;
    std::string profile;   // AWS --profile, Azure --subscription, or GCP --project
    std::string region;    // AWS --region, Azure location filter, or GCP zone/region
    bool production = false;
    std::string timezone;

    bool operator==(const CloudScope&) const = default;
};

// A saved or explicitly marked Cloud/VM host with its own profile/project, region/zone, production flag, and timezone.
// Appears directly in the Cloud & VMs tab and annotates any matching discovered target.
struct CloudHost {
    std::string name;           // display name (defaults to target)
    Provider provider = Provider::AwsSsm;
    std::string target;         // AWS instance ID, Azure VM name, GCP instance name, or Hyper-V VM name
    std::string profile;        // AWS --profile, Azure --subscription, or GCP --project
    std::string region;         // AWS --region, Azure location, or GCP --zone
    std::string resourceGroup;  // Azure resource group (required for Azure)
    std::string resourceId;     // optional Azure VM resource ID (for Bastion)
    std::string bastion;        // optional Azure Bastion name override
    std::string user;           // optional Azure username override
    bool production = false;
    std::string timezone;

    bool operator==(const CloudHost&) const = default;
};

struct CloudSettings {
    bool hyperv = true;
    bool awsSsm = true;
    bool azure = true;
    bool gcp = true;

    std::string hypervMode = "psdirect";  // "psdirect" or "vmconnect"
    std::string awsProfile;
    std::string awsRegion;
    std::string azureBastion;
    std::string azureBastionResourceGroup;
    std::string azureAuthType = "ssh-key";  // "ssh-key", "AAD", or "password"
    std::string azureUser;
    std::string gcpProject;
    std::string gcpZone;

    std::vector<CloudScope> scopes;
    std::vector<CloudHost> hosts;

    bool operator==(const CloudSettings&) const = default;
};

struct HyperVVm {
    std::string name;
    std::string state;
    std::string id;
    bool running = false;
    bool operator==(const HyperVVm&) const = default;
};

struct AwsSsmInstance {
    std::string instanceId;
    std::string computerName;
    std::string name;
    std::string pingStatus;
    std::string platformType;
    std::string ipAddress;
    bool online = false;
    bool operator==(const AwsSsmInstance&) const = default;
};

struct AzureBastionHost {
    std::string name;
    std::string resourceGroup;
    std::string location;
    bool operator==(const AzureBastionHost&) const = default;
};

struct AzureVm {
    std::string name;
    std::string resourceGroup;
    std::string resourceId;
    std::string powerState;
    std::string location;
    bool running = false;
    bool operator==(const AzureVm&) const = default;
};

struct GcpInstance {
    std::string name;
    std::string zone;
    std::string status;
    bool running = false;
    bool operator==(const GcpInstance&) const = default;
};

struct CloudTarget {
    Provider provider = Provider::HyperV;
    std::string profileId;
    std::string displayName;
    std::string sessionName;
    std::string kind;  // "vm" or "cloud"
    uint32_t color = 0x00A4EF;
    std::string commandLine;
    std::string targetId;       // instance ID or VM name (for matching saved CloudHost markings)
    std::string profile;        // AWS profile, Azure subscription, or GCP project
    std::string region;         // AWS region, Azure location, or GCP zone
    std::string resourceGroup;  // Azure resource group
    std::string resourceId;     // Azure resource ID
    bool production = false;
    std::string timezone;
    bool operator==(const CloudTarget&) const = default;
};

const char* ProviderName(Provider p);       // "hyperv", "aws", "azure", "gcp"
const char* ProviderLabel(Provider p);      // "Hyper-V", "AWS SSM", "Azure", "GCP IAP"
bool ParseProvider(const std::string& s, Provider& out);

// Reads/writes the top-level "cloud" object in settings.json; missing or invalid fields keep safe defaults.
CloudSettings ParseCloudSettings(const Json& obj);
Json CloudSettingsToJson(const CloudSettings& s);

// Validators for scopes and saved/marked hosts (returns empty string if valid).
std::string ValidateCloudScope(const CloudScope& scope);
std::string ValidateCloudHost(const CloudHost& host);

// Strict validators so untrusted discovery output or settings can never inject shell metacharacters or CLI flags.
bool IsHyperVVmName(const std::string& name);
bool IsAwsInstanceId(const std::string& id);
bool IsAwsToken(const std::string& s);
bool IsAzureName(const std::string& s);
bool IsAzureResourceId(const std::string& id);
bool IsAzureAuthType(const std::string& s);
bool IsUserName(const std::string& s);
bool IsGcpName(const std::string& s);

// Returns a copy of `base` with `scope`'s profile/region overlaid for CLI command generation.
CloudSettings ScopedSettings(const CloudSettings& base, const CloudScope& scope);

// Wraps an executable and argument tail for CreateProcessW / ConPTY: .cmd and .bat files run through cmd.exe /c.
std::string WrapCliCommand(const std::string& exePath, const std::string& args);

// Discovery command lines (arguments or full wrapped commands).
std::string HyperVListCommand(const std::string& powershellExe);
std::string AwsSsmListCommand(const std::string& awsExe, const CloudSettings& settings);
std::string AzureVmListCommand(const std::string& azExe, const std::string& subscription = {});
std::string AzureBastionListCommand(const std::string& azExe, const std::string& subscription = {});
std::string GcpInstancesListCommand(const std::string& gcloudExe, const CloudSettings& settings);

// Output parsers. Invalid or unsafe entries are skipped; by default only running/online targets are returned.
std::vector<HyperVVm> ParseHyperVVms(const std::string& jsonText, bool includeStopped = false);
std::vector<AwsSsmInstance> ParseAwsSsmInstances(const std::string& jsonText, bool includeOffline = false);
std::vector<AzureBastionHost> ParseAzureBastions(const std::string& jsonText);
std::vector<AzureVm> ParseAzureVms(const std::string& jsonText, bool includeStopped = false);
std::vector<GcpInstance> ParseGcpInstances(const std::string& jsonText, bool includeStopped = false);

// Extracts the short zone name (e.g. "us-central1-a") from either a full GCP zone URL or a plain zone string.
std::string ExtractGcpZone(const std::string& zoneField);

// Builds interactive session command lines. Returns empty string if any input fails validation.
std::string HyperVSessionCommand(const std::string& powershellExe, const std::string& vmconnectExe,
                                 const HyperVVm& vm, const CloudSettings& settings);
std::string AwsSsmSessionCommand(const std::string& awsExe, const AwsSsmInstance& inst,
                                 const CloudSettings& settings);
std::string AzureSessionCommand(const std::string& azExe, const AzureVm& vm,
                                const std::vector<AzureBastionHost>& bastions, const CloudSettings& settings,
                                bool* usedBastion = nullptr, const std::string& subscription = {});
std::string GcpIapSessionCommand(const std::string& gcloudExe, const GcpInstance& inst,
                                 const CloudSettings& settings);

// Convenience builders turning parsed items into plugin-ready CloudTarget profiles.
CloudTarget MakeHyperVTarget(const std::string& powershellExe, const std::string& vmconnectExe,
                             const HyperVVm& vm, const CloudSettings& settings);
CloudTarget MakeAwsSsmTarget(const std::string& awsExe, const AwsSsmInstance& inst, const CloudSettings& settings,
                             bool tagScopeInLabel = false);
CloudTarget MakeAzureTarget(const std::string& azExe, const AzureVm& vm,
                            const std::vector<AzureBastionHost>& bastions, const CloudSettings& settings,
                            const std::string& subscription = {}, bool tagScopeInLabel = false);
CloudTarget MakeGcpIapTarget(const std::string& gcloudExe, const GcpInstance& inst, const CloudSettings& settings,
                             bool tagScopeInLabel = false);

// Builds a runnable CloudTarget from a saved/marked CloudHost entry.
CloudTarget MakeSavedCloudTarget(const std::string& powershellExe, const std::string& vmconnectExe,
                                 const std::string& awsExe, const std::string& azExe, const std::string& gcloudExe,
                                 const CloudHost& host, const CloudSettings& settings);

// Applies matching CloudScope and CloudHost markings (production flag, timezone, profile/region) to a discovered target.
// Returns true if a saved CloudHost matched this target (so the caller can avoid listing a duplicate).
// Whether a saved host is the machine a target is: same provider and target, and the same profile, region and (Azure)
// resource group where both name one.
bool MatchesHost(const CloudHost& h, const CloudTarget& t);
// Whether looking for (and listing) a provider's machines is turned on.
bool ProviderEnabled(const CloudSettings& s, Provider p);

bool ApplyCloudMarkings(CloudTarget& target, const CloudSettings& settings, const CloudScope* scope = nullptr);

}  // namespace tn::cloud
