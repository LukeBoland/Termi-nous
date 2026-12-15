// SSH key management and known_hosts editing: listing keys in ~/.ssh with SHA-256 fingerprints and passphrase
// detection, generating keys through ssh-keygen, importing keys with owner-only Windows permissions, and inspecting
// or removing entries in known_hosts.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace tn {

enum class SshKeyType {
    Ed25519,
    Rsa4096,
    Ecdsa256,
    Ed25519Sk,  // FIDO2 / WebAuthn hardware key (e.g. YubiKey)
    EcdsaSk,
};

struct SshKeySpec {
    std::string name;     // filename inside the .ssh directory, e.g. "id_ed25519"
    SshKeyType type = SshKeyType::Ed25519;
    std::string comment;  // optional key comment (e.g. "user@host")
};

struct SshKeyInfo {
    std::string name;
    std::string privatePath;
    std::string publicPath;
    std::string algorithm;    // readable label: "Ed25519", "RSA", "ECDSA", "Ed25519 (FIDO2)", ...
    std::string fingerprint;  // "SHA256:..." when a .pub file is present
    std::string comment;
    std::string publicKey;    // trimmed line from .pub
    bool hasPrivate = false;
    bool hasPublic = false;
    bool encrypted = false;
};

struct PublicKeyParsed {
    std::string keyType;      // e.g. "ssh-ed25519"
    std::string algorithm;    // readable label: "Ed25519"
    std::string fingerprint;  // "SHA256:..."
    std::string comment;
    std::string normalized;   // trimmed full line
};

struct KnownHostEntry {
    size_t lineIndex = 0;  // 0-based line number in known_hosts
    std::string marker;    // "@cert-authority", "@revoked", or ""
    std::string hosts;     // host pattern(s) or "|1|..." hashed entry
    std::string keyType;
    std::string algorithm;
    std::string fingerprint;
    bool hashed = false;
};

// Pure helpers (unit-tested without touching ~/.ssh).
std::string Sha256Fingerprint(const std::vector<uint8_t>& blob);
bool DecodeBase64(const std::string& text, std::vector<uint8_t>& out);
bool ParsePublicKeyLine(const std::string& line, PublicKeyParsed& out);
bool LooksLikePrivateKey(const std::string& text);
bool IsEncryptedPrivateKey(const std::string& text);
const char* SshKeyTypeCliName(SshKeyType type);
const char* SshKeyTypeLabel(SshKeyType type);
std::string DefaultKeyNameForType(SshKeyType type);
std::string ValidateKeyName(const std::string& name);
std::string ValidateKeyComment(const std::string& comment);
// Builds the quoted Windows command line for ssh-keygen.exe (empty if spec is invalid). A passphrase never goes on
// it, where other programs could read it: with none, -N ""; with one, ssh-keygen asks its askpass program for it.
std::wstring BuildKeygenCommandLine(const SshKeySpec& spec, const std::wstring& outputPath, const std::string& passphrase);

std::vector<KnownHostEntry> ParseKnownHosts(const std::string& text);
std::string RemoveKnownHostLine(const std::string& text, size_t lineIndex);

// Filesystem operations (parameterized on `sshDir` so tests use a temporary directory).
std::wstring DefaultSshDirectory();
std::vector<SshKeyInfo> ListSshKeys(const std::wstring& sshDir);
bool ReadKnownHostsFile(const std::wstring& sshDir, std::vector<KnownHostEntry>& entries, std::string& error);
bool RemoveKnownHostEntry(const std::wstring& sshDir, size_t lineIndex, std::string& error);
// With a passphrase, `askPassEnvironment` ("NAME=value" entries, such as SSH_ASKPASS and SSH_ASKPASS_REQUIRE=force)
// says how ssh-keygen gets it; without them, a passphrase is refused. Window messages sent to this thread are
// handled while ssh-keygen runs, so an askpass answered from this thread's windows can be.
bool GenerateSshKey(const std::wstring& sshDir, const SshKeySpec& spec, const std::string& passphrase, std::string& error,
                    const std::vector<std::wstring>& askPassEnvironment = {});
bool ImportSshKey(const std::wstring& sshDir, const std::wstring& sourcePrivatePath, const std::string& destName,
                  std::string& error);
bool DeleteSshKey(const SshKeyInfo& key, std::string& error);

}  // namespace tn
