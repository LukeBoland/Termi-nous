// Portable logic for the Cloud & VMs plugin: settings, input validation, JSON parsing for Hyper-V VMs, AWS SSM,
// Azure Bastion / Azure CLI, and GCP IAP, and building safe session command lines.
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
    bool operator==(const CloudTarget&) const = default;
};

// Reads the optional top-level "cloud" object from settings.json; missing or invalid fields keep safe defaults.
CloudSettings ParseCloudSettings(const Json& obj);

// Strict validators so untrusted discovery output or settings can never inject shell metacharacters or CLI flags.
bool IsHyperVVmName(const std::string& name);
bool IsAwsInstanceId(const std::string& id);
bool IsAwsToken(const std::string& s);
bool IsAzureName(const std::string& s);
bool IsAzureResourceId(const std::string& id);
bool IsAzureAuthType(const std::string& s);
bool IsUserName(const std::string& s);
bool IsGcpName(const std::string& s);

// Wraps an executable and argument tail for CreateProcessW / ConPTY: .cmd and .bat files run through cmd.exe /c.
std::string WrapCliCommand(const std::string& exePath, const std::string& args);

// Discovery command lines (arguments or full wrapped commands).
std::string HyperVListCommand(const std::string& powershellExe);
std::string AwsSsmListCommand(const std::string& awsExe, const CloudSettings& settings);
std::string AzureVmListCommand(const std::string& azExe);
std::string AzureBastionListCommand(const std::string& azExe);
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
                                bool* usedBastion = nullptr);
std::string GcpIapSessionCommand(const std::string& gcloudExe, const GcpInstance& inst,
                                 const CloudSettings& settings);

// Convenience builders turning parsed items into plugin-ready CloudTarget profiles.
CloudTarget MakeHyperVTarget(const std::string& powershellExe, const std::string& vmconnectExe,
                             const HyperVVm& vm, const CloudSettings& settings);
CloudTarget MakeAwsSsmTarget(const std::string& awsExe, const AwsSsmInstance& inst, const CloudSettings& settings);
CloudTarget MakeAzureTarget(const std::string& azExe, const AzureVm& vm,
                            const std::vector<AzureBastionHost>& bastions, const CloudSettings& settings);
CloudTarget MakeGcpIapTarget(const std::string& gcloudExe, const GcpInstance& inst, const CloudSettings& settings);

}  // namespace tn::cloud
