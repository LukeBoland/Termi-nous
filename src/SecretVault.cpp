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

std::string LowerAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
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

}  // namespace tn
