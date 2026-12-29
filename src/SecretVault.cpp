#include "SecretVault.h"

#include <algorithm>
#include <cctype>
#include <cstring>

#include "Utf.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincred.h>
#pragma comment(lib, "advapi32.lib")
#endif

namespace tn {

namespace {

constexpr wchar_t kVaultTargetPrefix[] = L"Termi-nous Secret: ";
constexpr char kVaultRefPrefix[] = "vault:";
constexpr wchar_t kSavedByUs[] = L"Saved by Termi-nous";  // the comment of a generic credential added here

std::string LowerAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

#ifdef _WIN32
// Programs save them either as UTF-16 (cmdkey, most Windows programs) or as bytes. UTF-16 has zeros or other control
// characters in it, or isn't UTF-8, unless every letter is one such as a Chinese one whose bytes look like two others.
bool IsUtf16(const BYTE* blob, DWORD size) {
    if (size % 2 != 0) return false;
    if (std::any_of(blob, blob + size, [](BYTE b) { return b < 0x20; })) return true;
    return size > 0 && MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, reinterpret_cast<const char*>(blob), static_cast<int>(size), nullptr, 0) == 0;
}
#endif

// As Windows compares their names.
bool SameRef(const std::string& a, const std::string& b) {
    return a == b || ((a.rfind("vault:", 0) == 0 || a.rfind("cred:", 0) == 0) && LowerAscii(a) == LowerAscii(b));
}

void FindUses(const Json& value, const std::string& ref, std::string label, std::vector<std::string>& uses) {
    if (value.isString()) {
        if (SameRef(value.asString(), ref) && std::find(uses.begin(), uses.end(), label) == uses.end()) uses.push_back(label);
        return;
    }
    if (value.isObject() && value["name"].isString() && !value["name"].asString().empty()) label = value["name"].asString();
    for (size_t i = 0; value.isObject() && i < value.objectSize(); ++i) FindUses(value.valueAt(i), ref, label, uses);
    for (size_t i = 0; value.isArray() && i < value.size(); ++i) FindUses(value.at(i), ref, label, uses);
}

Json Renamed(const Json& value, const std::string& from, const std::string& to, bool& changed) {
    if (value.isString() && SameRef(value.asString(), from)) {
        changed = true;
        return Json(to);
    }
    if (!value.isObject() && !value.isArray()) return value;
    Json out = value.isObject() ? Json::MakeObject() : Json::MakeArray();
    for (size_t i = 0; value.isObject() && i < value.objectSize(); ++i) out.set(value.keyAt(i), Renamed(value.valueAt(i), from, to, changed));
    for (size_t i = 0; value.isArray() && i < value.size(); ++i) out.push(Renamed(value.at(i), from, to, changed));
    return out;
}

}  // namespace

std::string ValidateVaultSecretName(const std::string& name) {
    if (name.empty()) return "Enter a name for the secret.";
    if (name.size() > 120) return "The secret name is too long.";
    if (std::isspace(static_cast<unsigned char>(name.front())) || std::isspace(static_cast<unsigned char>(name.back())))
        return "The secret name can't start or end with a space.";
    for (unsigned char c : name) {
        if (std::isalnum(c) || c == '_' || c == '-' || c == '.' || c == '/' || c == ':') continue;
        return "Use letters, digits, '_', '-', '.', '/' or ':' in a secret name.";
    }
    return {};
}

bool ParseVaultRef(const std::string& value, std::string& secretName) {
    secretName.clear();
    if (value.rfind(kVaultRefPrefix, 0) != 0) return false;
    const std::string candidate = value.substr(std::char_traits<char>::length(kVaultRefPrefix));
    if (!ValidateVaultSecretName(candidate).empty()) return false;
    secretName = candidate;
    return true;
}

std::wstring VaultCredentialTarget(const std::string& name) {
    return std::wstring(kVaultTargetPrefix) + Utf8ToWide(name);
}

std::vector<std::pair<std::string, std::string>> ResolveVaultEnvironment(
    const std::vector<std::pair<std::string, std::string>>& env,
    const std::function<bool(const std::string&, std::string&)>& lookup,
    std::vector<std::string>* missing) {
    std::vector<std::pair<std::string, std::string>> out;
    out.reserve(env.size());
    for (const auto& kv : env) {
        std::string secretName;
        if (ParseVaultRef(kv.second, secretName)) {
            std::string secretVal;
            if (lookup && lookup(secretName, secretVal)) {
                out.emplace_back(kv.first, std::move(secretVal));
            } else if (missing) {
                missing->push_back(secretName);
            }
        } else {
            out.push_back(kv);
        }
    }
    return out;
}

void WipeString(std::string& s) {
    if (!s.empty()) {
#ifdef _WIN32
        SecureZeroMemory(s.data(), s.size());
#else
        for (char& c : s) *static_cast<volatile char*>(&c) = 0;
#endif
    }
    s.clear();
}

void WipeWideBuffer(std::vector<wchar_t>& buf) {
    if (!buf.empty()) {
#ifdef _WIN32
        SecureZeroMemory(buf.data(), buf.size() * sizeof(wchar_t));
#else
        for (wchar_t& c : buf) *static_cast<volatile wchar_t*>(&c) = 0;
#endif
    }
    buf.clear();
}

std::vector<std::string> ListVaultSecrets() {
    std::vector<std::string> names;
#ifdef _WIN32
    DWORD count = 0;
    PCREDENTIALW* creds = nullptr;
    const std::wstring filter = std::wstring(kVaultTargetPrefix) + L"*";
    if (!CredEnumerateW(filter.c_str(), 0, &count, &creds)) return names;
    const size_t prefixLen = std::char_traits<wchar_t>::length(kVaultTargetPrefix);
    for (DWORD i = 0; i < count; ++i) {
        if (!creds[i]) continue;
        if (creds[i]->CredentialBlob && creds[i]->CredentialBlobSize > 0)
            SecureZeroMemory(creds[i]->CredentialBlob, creds[i]->CredentialBlobSize);
        if (creds[i]->Type == CRED_TYPE_GENERIC && creds[i]->TargetName) {
            const std::wstring target(creds[i]->TargetName);
            if (target.size() > prefixLen && target.rfind(kVaultTargetPrefix, 0) == 0)
                names.push_back(WideToUtf8(target.substr(prefixLen)));
        }
    }
    CredFree(creds);
    std::sort(names.begin(), names.end(), [](const std::string& a, const std::string& b) {
        return LowerAscii(a) < LowerAscii(b);
    });
#endif
    return names;
}

bool GetVaultSecret(const std::string& name, std::string& valueOut) {
    valueOut.clear();
    if (!ValidateVaultSecretName(name).empty()) return false;
#ifdef _WIN32
    PCREDENTIALW cred = nullptr;
    const std::wstring target = VaultCredentialTarget(name);
    if (!CredReadW(target.c_str(), CRED_TYPE_GENERIC, 0, &cred) || !cred) return false;
    if (cred->CredentialBlob && cred->CredentialBlobSize > 0) {
        valueOut.assign(reinterpret_cast<const char*>(cred->CredentialBlob), cred->CredentialBlobSize);
        SecureZeroMemory(cred->CredentialBlob, cred->CredentialBlobSize);
    }
    CredFree(cred);
    return true;
#else
    return false;
#endif
}

bool SetVaultSecret(const std::string& name, const std::string& value, std::string* error) {
    const std::string bad = ValidateVaultSecretName(name);
    if (!bad.empty()) {
        if (error) *error = bad;
        return false;
    }
    if (value.empty()) {
        if (error) *error = "Enter a value for the secret.";
        return false;
    }
    if (value.size() > 2560) {
        // Windows Credential Manager generic credential blobs are capped at CRED_MAX_CREDENTIAL_BLOB_SIZE (2560 bytes).
        if (error) *error = "The secret value is too large for Windows Credential Manager (max 2560 bytes).";
        return false;
    }
#ifdef _WIN32
    std::wstring target = VaultCredentialTarget(name);
    std::wstring comment = L"Termi-nous secret vault entry";
    std::vector<BYTE> blob(value.begin(), value.end());
    CREDENTIALW cred{};
    cred.Type = CRED_TYPE_GENERIC;
    cred.TargetName = target.data();
    cred.Comment = comment.data();
    cred.CredentialBlobSize = static_cast<DWORD>(blob.size());
    cred.CredentialBlob = blob.data();
    cred.Persist = CRED_PERSIST_LOCAL_MACHINE;
    const BOOL ok = CredWriteW(&cred, 0);
    if (!blob.empty()) SecureZeroMemory(blob.data(), blob.size());
    if (!ok) {
        if (error) *error = "Couldn't save the secret in Windows Credential Manager.";
        return false;
    }
    return true;
#else
    if (error) *error = "Windows Credential Manager is only available on Windows.";
    return false;
#endif
}

bool DeleteVaultSecret(const std::string& name, std::string* error) {
    const std::string bad = ValidateVaultSecretName(name);
    if (!bad.empty()) {
        if (error) *error = bad;
        return false;
    }
#ifdef _WIN32
    const std::wstring target = VaultCredentialTarget(name);
    if (!CredDeleteW(target.c_str(), CRED_TYPE_GENERIC, 0)) {
        if (error) *error = "Couldn't delete the secret from Windows Credential Manager.";
        return false;
    }
    return true;
#else
    if (error) *error = "Windows Credential Manager is only available on Windows.";
    return false;
#endif
}

bool SetGenericCredential(const std::string& targetName, const std::string& username, const std::string& value,
                          std::string* error) {
    CredentialRef parsed;
    if (targetName.empty() || !ParseCredentialRef("cred:" + targetName, parsed)) {
        if (error) *error = "Enter a valid credential name (up to 256 characters, no control characters or '*').";
        return false;
    }
    if (targetName.rfind("Termi-nous ", 0) == 0) {
        if (error) *error = "Names starting with \"Termi-nous \" are reserved; pick another name or save to Secret Vault.";
        return false;
    }
    if (value.empty()) {
        if (error) *error = "Enter a password or secret value.";
        return false;
    }
#ifdef _WIN32
    std::wstring wideVal = Utf8ToWide(value);
    const size_t byteLen = wideVal.size() * sizeof(wchar_t);
    if (byteLen > 2560) {
        SecureZeroMemory(wideVal.data(), byteLen);
        if (error) *error = "The secret value is too large for Windows Credential Manager (max 1280 characters).";
        return false;
    }
    std::wstring target = Utf8ToWide(targetName);
    std::wstring user = Utf8ToWide(username);
    std::wstring comment = kSavedByUs;
    CREDENTIALW cred{};
    cred.Type = CRED_TYPE_GENERIC;
    cred.TargetName = target.data();
    cred.Comment = comment.data();
    if (!user.empty()) cred.UserName = user.data();
    cred.CredentialBlobSize = static_cast<DWORD>(byteLen);
    cred.CredentialBlob = reinterpret_cast<LPBYTE>(wideVal.data());
    cred.Persist = CRED_PERSIST_LOCAL_MACHINE;
    const BOOL ok = CredWriteW(&cred, 0);
    if (!wideVal.empty()) SecureZeroMemory(wideVal.data(), byteLen);
    if (!ok) {
        if (error) *error = "Couldn't save the credential in Windows Credential Manager.";
        return false;
    }
    return true;
#else
    (void)username;
    if (error) *error = "Windows Credential Manager is only available on Windows.";
    return false;
#endif
}

bool DeleteGenericCredential(const std::string& targetName, std::string* error) {
    CredentialRef parsed;
    if (targetName.empty() || !ParseCredentialRef("cred:" + targetName, parsed)) {
        if (error) *error = "Invalid credential target name.";
        return false;
    }
#ifdef _WIN32
    if (!CredDeleteW(Utf8ToWide(targetName).c_str(), CRED_TYPE_GENERIC, 0)) {
        if (error) *error = "Couldn't delete the credential from Windows Credential Manager.";
        return false;
    }
    return true;
#else
    if (error) *error = "Windows Credential Manager is only available on Windows.";
    return false;
#endif
}

bool ParseCredentialRef(const std::string& text, CredentialRef& ref) {
    if (text.rfind("vault:", 0) == 0) {
        ref.kind = CredentialRef::Vault;
        ref.name = text.substr(6);
        return ValidateVaultSecretName(ref.name).empty();
    }
    if (text.rfind("cred:", 0) == 0) {
        ref.kind = CredentialRef::Generic;
        ref.name = text.substr(5);
        if (ref.name.empty() || ref.name.size() > 256) return false;
        // No control characters, and no wildcards (which CredRead doesn't take, and CredEnumerate would widen).
        return std::none_of(ref.name.begin(), ref.name.end(),
                            [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7F || c == '*'; });
    }
    // A password manager's entry, read by the Password Managers plugin: op:, bw:, dashlane:, keeper: and keepass:.
    for (const char* prefix : {"op:", "bw:", "dashlane:", "keeper:", "keepass:"}) {
        const std::string p = prefix;
        if (text.rfind(p, 0) != 0) continue;
        const std::string id = text.substr(p.size());
        if (id.empty() || id.size() > 1024 ||
            std::any_of(id.begin(), id.end(), [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7F; }))
            return false;
        // KeePass: the database's path, then | and the entry's path in it.
        if (p == "keepass:") {
            const size_t bar = id.find('|');
            if (bar == 0 || bar == std::string::npos || bar + 1 == id.size()) return false;
        }
        ref.kind = CredentialRef::Manager;
        ref.manager = p.substr(0, p.size() - 1);
        ref.name = id;
        return true;
    }
    return false;
}

std::string ValidateCredentialRef(const std::string& text) {
    if (text.empty()) return {};
    CredentialRef ref;
    if (ParseCredentialRef(text, ref)) return {};
    return "The saved password must be vault:<name> (a Secret Vault entry), cred:<name> (a Windows Credential Manager "
           "entry), or a password manager's entry as Choose... gives it (op:, bw:, dashlane:, keeper: or keepass:).";
}

bool IsManagerRef(const std::string& text) {
    CredentialRef ref;
    return ParseCredentialRef(text, ref) && ref.kind == CredentialRef::Manager;
}

bool ReadCredentialRef(const std::string& text, std::string& secret) {
    secret.clear();
    CredentialRef ref;
    if (!ParseCredentialRef(text, ref) || ref.kind == CredentialRef::Manager) return false;
    if (ref.kind == CredentialRef::Vault) return GetVaultSecret(ref.name, secret);
#ifdef _WIN32
    PCREDENTIALW cred = nullptr;
    if (!CredReadW(Utf8ToWide(ref.name).c_str(), CRED_TYPE_GENERIC, 0, &cred) || !cred) return false;
    if (cred->CredentialBlob && cred->CredentialBlobSize > 0) {
        const auto* blob = cred->CredentialBlob;
        const DWORD size = cred->CredentialBlobSize;
        if (IsUtf16(blob, size)) {
            std::wstring w(reinterpret_cast<const wchar_t*>(blob), size / 2);
            secret = WideToUtf8(w);
            SecureZeroMemory(w.data(), w.size() * sizeof(wchar_t));
        } else {
            secret.assign(reinterpret_cast<const char*>(blob), size);
        }
        SecureZeroMemory(cred->CredentialBlob, size);
    }
    CredFree(cred);
    return !secret.empty();
#else
    return false;
#endif
}

std::vector<std::string> ListCredentialRefs() {
    std::vector<std::string> refs;
    for (const SavedCredential& c : ListCredentials())
        if (!c.own) refs.push_back(c.ref);
    return refs;
}

std::vector<SavedCredential> ListCredentials() {
    std::vector<SavedCredential> all;
    for (const std::string& name : ListVaultSecrets()) all.push_back({"vault:" + name, name, "", "Secret Vault", true});
#ifdef _WIN32
    DWORD count = 0;
    PCREDENTIALW* creds = nullptr;
    std::vector<SavedCredential> generic;
    if (CredEnumerateW(nullptr, 0, &count, &creds)) {
        for (DWORD i = 0; i < count; ++i) {
            if (!creds[i]) continue;
            if (creds[i]->CredentialBlob && creds[i]->CredentialBlobSize > 0)
                SecureZeroMemory(creds[i]->CredentialBlob, creds[i]->CredentialBlobSize);
            if (creds[i]->Type != CRED_TYPE_GENERIC || !creds[i]->TargetName) continue;
            std::wstring target(creds[i]->TargetName);
            if (target.rfind(L"LegacyGeneric:target=", 0) == 0) target = target.substr(21);
            if (target.rfind(kVaultTargetPrefix, 0) == 0) continue;  // listed above
            SavedCredential c;
            c.name = WideToUtf8(target);
            c.ref = "cred:" + c.name;
            c.keptIn = "Credential Manager";
            CredentialRef parsed;
            if (!ParseCredentialRef(c.ref, parsed)) continue;
            if (creds[i]->UserName) c.user = WideToUtf8(creds[i]->UserName);
            if (target.rfind(L"Termi-nous ", 0) == 0) {
                c.own = true;
                c.keptIn = "Termi-nous";
                c.name = c.name.substr(11);  // "VNC <host>:<port>", "AI <provider>"
                c.user.clear();              // which only says what it is
            } else {
                c.hasUser = true;
                c.renamable = creds[i]->Comment && std::wstring(creds[i]->Comment) == kSavedByUs;
            }
            generic.push_back(std::move(c));
        }
        CredFree(creds);
    }
    std::sort(generic.begin(), generic.end(), [](const SavedCredential& a, const SavedCredential& b) {
        return std::make_pair(!a.own, LowerAscii(a.ref)) < std::make_pair(!b.own, LowerAscii(b.ref));
    });
    generic.erase(std::unique(generic.begin(), generic.end(), [](const auto& a, const auto& b) { return a.ref == b.ref; }), generic.end());
    all.insert(all.end(), generic.begin(), generic.end());
#endif
    return all;
}

std::vector<std::pair<std::string, std::string>> BuiltInSaveTargets() {
    return {{"vault", "Termi-nous Secret Vault (Windows Credential Manager)"}, {"cred", "Windows Credential Manager (Generic)"}};
}

bool SaveBuiltInSecret(const std::string& target, const std::string& name, const std::string& user, const std::string& secret,
                       std::string& ref, std::string& error) {
    const bool ok = target == "vault" ? SetVaultSecret(name, secret, &error) : SetGenericCredential(name, user, secret, &error);
    if (ok) ref = target + ":" + name;
    return ok;
}

bool ChangeCredential(const std::string& ref, const std::string& newName, const std::string& user, const std::string& secret,
                      std::string& newRef, std::string& error) {
    CredentialRef parsed;
    if (!ParseCredentialRef(ref, parsed) || parsed.kind == CredentialRef::Manager) {
        error = "Only credentials in Windows Credential Manager can be edited here.";
        return false;
    }
#ifdef _WIN32
    const bool vault = parsed.kind == CredentialRef::Vault;
    const std::string name = newName.empty() ? parsed.name : newName;
    if (name != parsed.name) {
        CredentialRef renamed;
        if (vault) error = ValidateVaultSecretName(name);
        else if (!ParseCredentialRef("cred:" + name, renamed)) error = "Enter a valid credential name (up to 256 characters, no control characters or '*').";
        else if (name.rfind("Termi-nous ", 0) == 0 || parsed.name.rfind("Termi-nous ", 0) == 0) error = "Names starting with \"Termi-nous \" are reserved.";
        else error.clear();
        if (!error.empty()) return false;
    }
    const auto target = [&](const std::string& n) { return vault ? VaultCredentialTarget(n) : Utf8ToWide(n); };
    const std::wstring from = target(parsed.name);
    std::wstring to = target(name);
    const bool sameEntry = CompareStringOrdinal(from.c_str(), -1, to.c_str(), -1, TRUE) == CSTR_EQUAL;
    PCREDENTIALW cred = nullptr;
    if (!sameEntry && CredReadW(to.c_str(), CRED_TYPE_GENERIC, 0, &cred)) {
        if (cred->CredentialBlob) SecureZeroMemory(cred->CredentialBlob, cred->CredentialBlobSize);
        CredFree(cred);
        error = "There is already a credential named \"" + name + "\". Use another name, or edit that one.";
        return false;
    }
    if (!CredReadW(from.c_str(), CRED_TYPE_GENERIC, 0, &cred) || !cred) {
        error = "\"" + parsed.name + "\" isn't in Windows Credential Manager any more.";
        return false;
    }
    // The secret as its program wrote it, so that it can still read it.
    const CREDENTIALW old = *cred;
    std::vector<BYTE> blob(old.CredentialBlob, old.CredentialBlob + old.CredentialBlobSize);
    if (!secret.empty()) {
        if (!vault && IsUtf16(old.CredentialBlob, old.CredentialBlobSize)) {
            std::wstring wide = Utf8ToWide(secret);
            const auto* bytes = reinterpret_cast<const BYTE*>(wide.data());
            blob.assign(bytes, bytes + wide.size() * sizeof(wchar_t));
            SecureZeroMemory(wide.data(), wide.size() * sizeof(wchar_t));
        } else {
            blob.assign(secret.begin(), secret.end());
        }
    }
    std::wstring wideUser = Utf8ToWide(user);
    CREDENTIALW changed = old;
    changed.Flags = 0;
    changed.TargetName = to.data();
    changed.TargetAlias = nullptr;
    changed.CredentialBlob = blob.data();
    changed.CredentialBlobSize = static_cast<DWORD>(blob.size());
    if (!vault && parsed.name.rfind("Termi-nous ", 0) != 0) changed.UserName = wideUser.empty() ? nullptr : wideUser.data();
    bool ok = false;
    if (blob.size() > CRED_MAX_CREDENTIAL_BLOB_SIZE) {
        error = "The password is too large for Windows Credential Manager (max 2560 bytes).";
    } else {
        // Other capitals alone: Windows would keep both, and read or delete either for both names. So the old one goes
        // first, and comes back if the new one can't be saved. Otherwise it goes last, so that it can't get lost.
        const bool capitals = sameEntry && from != to;
        if (capitals) CredDeleteW(from.c_str(), CRED_TYPE_GENERIC, 0);
        ok = CredWriteW(&changed, 0) != FALSE;
        if (!ok) {
            error = "Couldn't save the credential in Windows Credential Manager.";
            if (capitals) CredWriteW(cred, 0);
        } else if (!sameEntry && !CredDeleteW(from.c_str(), CRED_TYPE_GENERIC, 0)) {
            ok = false;
            error = "It was saved as \"" + name + "\", but \"" + parsed.name + "\" couldn't be deleted from Windows Credential Manager.";
        }
    }
    if (!blob.empty()) SecureZeroMemory(blob.data(), blob.size());
    if (cred->CredentialBlob) SecureZeroMemory(cred->CredentialBlob, cred->CredentialBlobSize);
    CredFree(cred);
    if (ok) newRef = (vault ? "vault:" : "cred:") + name;
    return ok;
#else
    (void)newName, (void)user, (void)secret, (void)newRef;
    error = "Windows Credential Manager is only available on Windows.";
    return false;
#endif
}

bool DeleteCredential(const std::string& ref, std::string* error) {
    CredentialRef parsed;
    if (!ParseCredentialRef(ref, parsed) || parsed.kind == CredentialRef::Manager) {
        if (error) *error = "Only credentials in Windows Credential Manager can be deleted here.";
        return false;
    }
    return parsed.kind == CredentialRef::Vault ? DeleteVaultSecret(parsed.name, error) : DeleteGenericCredential(parsed.name, error);
}

std::vector<std::string> CredentialUses(const Json& settings, const std::string& ref) {
    std::vector<std::string> uses;
    for (size_t i = 0; settings.isObject() && i < settings.objectSize(); ++i)
        FindUses(settings.valueAt(i), ref, settings.keyAt(i) == "networkMap" ? "Network Map" : settings.keyAt(i), uses);
    return uses;
}

std::vector<std::pair<std::string, Json>> CredentialRenamed(const Json& settings, const std::string& from, const std::string& to) {
    std::vector<std::pair<std::string, Json>> changes;
    for (size_t i = 0; settings.isObject() && i < settings.objectSize(); ++i) {
        bool changed = false;
        Json value = Renamed(settings.valueAt(i), from, to, changed);
        if (changed) changes.emplace_back(settings.keyAt(i), std::move(value));
    }
    return changes;
}

}  // namespace tn
