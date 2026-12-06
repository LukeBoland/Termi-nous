// Built-in secret vault backed by Windows Credential Manager: stores named secrets outside settings.json and resolves
// "vault:<name>" references in profile environment variables when a session starts, wiping temporary buffers afterwards.
#pragma once

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace tn {

// Validates a vault secret name (non-empty, safe characters, no Credential Manager wildcards).
std::string ValidateVaultSecretName(const std::string& name);

// Returns true and sets `secretName` when `value` is a valid "vault:<name>" reference.
bool ParseVaultRef(const std::string& value, std::string& secretName);

// Windows Credential Manager target name for `name`: "Termi-nous Secret: <name>".
std::wstring VaultCredentialTarget(const std::string& name);

// Resolves any "vault:<name>" entries in `env` via `lookup`. Missing secrets are omitted (never passed literally) and
// their names are appended to `missing` when non-null.
std::vector<std::pair<std::string, std::string>> ResolveVaultEnvironment(
    const std::vector<std::pair<std::string, std::string>>& env,
    const std::function<bool(const std::string&, std::string&)>& lookup,
    std::vector<std::string>* missing = nullptr);

// Securely wipes memory holding secret text.
void WipeString(std::string& s);
void WipeWideBuffer(std::vector<wchar_t>& buf);

// Windows Credential Manager operations (names only in ListVaultSecrets; values never stored in settings.json).
std::vector<std::string> ListVaultSecrets();
bool GetVaultSecret(const std::string& name, std::string& valueOut);
bool SetVaultSecret(const std::string& name, const std::string& value, std::string* error = nullptr);
bool DeleteVaultSecret(const std::string& name, std::string* error = nullptr);

}  // namespace tn
