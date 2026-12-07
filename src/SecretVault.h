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

// A saved password, as a host names where it comes from ("passwordFrom"): "vault:<name>" for an entry of the Secret
// Vault, "cred:<target>" for a generic Windows Credential Manager entry (as other programs and `cmdkey /generic`
// save them), or a password manager's entry, which the Password Managers plugin reads: "op:<id>" (1Password),
// "bw:<id>" (Bitwarden), "dashlane:<id>", "keeper:<uid>" or "keepass:<database>|<entry path>".
struct CredentialRef {
    enum Kind { Vault, Generic, Manager } kind = Vault;
    std::string name;     // the entry's name or id
    std::string manager;  // for Manager: "op", "bw", "dashlane", "keeper" or "keepass"
};
bool ParseCredentialRef(const std::string& text, CredentialRef& ref);
// Why `text` can't name a saved password, or nothing if it can (or is empty, naming none).
std::string ValidateCredentialRef(const std::string& text);
// Whether it names a password manager's entry, which only the Password Managers plugin can read.
bool IsManagerRef(const std::string& text);
// The secret it names, read from Windows Credential Manager. False if there is none, or it is a password manager's
// (read through the host's ReadSavedPassword instead).
bool ReadCredentialRef(const std::string& text, std::string& secret);
// What can be named: the Secret Vault's entries ("vault:...") and generic Credential Manager entries ("cred:..."),
// leaving out Termi-nous's own (its AI keys and VNC passwords).
std::vector<std::string> ListCredentialRefs();

}  // namespace tn
