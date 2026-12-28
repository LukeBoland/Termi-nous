// Built-in secret vault backed by Windows Credential Manager: stores named secrets outside settings.json and resolves
// "vault:<name>" references in profile environment variables when a session starts, wiping temporary buffers afterwards.
#pragma once

#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "Json.h"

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
// Writes/deletes a generic Windows Credential Manager entry referenced as "cred:<targetName>".
bool SetGenericCredential(const std::string& targetName, const std::string& username, const std::string& value,
                          std::string* error = nullptr);
bool DeleteGenericCredential(const std::string& targetName, std::string* error = nullptr);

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
// A password manager's entry asked for by ssh's askpass program (Termi-nous run again, without plugins), from the SSH
// plugin's broker in the Termi-nous that started ssh. TERMINOUS_ASKPASS_BROKER holds "<window>:<token>" (the window as
// a number). The askpass box sends WM_COPYDATA to that window, with its own window as wParam: kAskPassRequest and
// "<token>\n<reference>". The broker answers with WM_COPYDATA to that window before returning: kAskPassReply and "1"
// followed by the password, or "0" followed by why not.
inline constexpr unsigned long kAskPassRequest = 0x544E4151;  // "TNAQ"
inline constexpr unsigned long kAskPassReply = 0x544E4152;    // "TNAR"

// What can be named: the Secret Vault's entries ("vault:...") and generic Credential Manager entries ("cred:..."),
// leaving out Termi-nous's own (its AI keys and VNC passwords).
std::vector<std::string> ListCredentialRefs();

// --- All credentials, for the window that manages them (CredentialsDialog)

struct SavedCredential {
    std::string ref;   // "vault:..." or "cred:...", also for Termi-nous's own; or a password manager's
    std::string name;  // as shown
    std::string user;
    std::string keptIn;
    bool renamable = false;  // not what another program saved, which it finds by that name
    bool hasUser = false;    // whether its user name can be set
    bool own = false;        // a VNC view's password or an AI key: used where it was saved, and never named elsewhere
    bool manager = false;    // a password manager's
};
// Those in Windows Credential Manager: the vault's, Termi-nous's own, then the other generic ones. No passwords.
std::vector<SavedCredential> ListCredentials();
// Where a new one can go without plugins ("vault", "cred"), with labels; and saving one there.
std::vector<std::pair<std::string, std::string>> BuiltInSaveTargets();
bool SaveBuiltInSecret(const std::string& target, const std::string& name, const std::string& user, const std::string& secret,
                       std::string& ref, std::string& error);
// Gives a vault: or cred: entry a new name, user name or secret; an empty name or secret stays as it is. All else that
// another program saved with it stays too. A name that is taken is refused. `newRef` is what it is called now.
bool ChangeCredential(const std::string& ref, const std::string& newName, const std::string& user, const std::string& secret,
                      std::string& newRef, std::string& error);
bool DeleteCredential(const std::string& ref, std::string* error = nullptr);
// What in the settings names a credential: each host, profile and so on, by name. And the settings that change, with
// their new values, when it gets a new reference.
std::vector<std::string> CredentialUses(const Json& settings, const std::string& ref);
std::vector<std::pair<std::string, Json>> CredentialRenamed(const Json& settings, const std::string& from, const std::string& to);

}  // namespace tn
