#include "SshKeys.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "FileNames.h"
#include "Utf.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <aclapi.h>
#include <shlobj.h>
#endif

namespace tn {

namespace {

// Self-contained FIPS 180-4 SHA-256 so OpenSSH SHA256:<base64> fingerprints work identically on all platforms
// without spawning ssh-keygen -l per file.
std::array<uint8_t, 32> Sha256Bytes(const uint8_t* data, size_t len) {
    static constexpr uint32_t kK[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
    };
    auto rotr = [](uint32_t x, unsigned n) -> uint32_t { return (x >> n) | (x << (32u - n)); };
    uint32_t h[8] = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                     0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};

    const uint64_t bitLen = static_cast<uint64_t>(len) * 8u;
    const size_t paddedLen = ((len + 9 + 63) / 64) * 64;
    std::vector<uint8_t> msg(paddedLen, 0);
    if (len > 0) std::memcpy(msg.data(), data, len);
    msg[len] = 0x80;
    for (int i = 0; i < 8; ++i) msg[paddedLen - 1 - i] = static_cast<uint8_t>((bitLen >> (i * 8)) & 0xFFu);

    for (size_t off = 0; off < paddedLen; off += 64) {
        uint32_t w[64];
        for (int i = 0; i < 16; ++i) {
            const size_t p = off + static_cast<size_t>(i) * 4;
            w[i] = (static_cast<uint32_t>(msg[p]) << 24) | (static_cast<uint32_t>(msg[p + 1]) << 16) |
                   (static_cast<uint32_t>(msg[p + 2]) << 8) | static_cast<uint32_t>(msg[p + 3]);
        }
        for (int i = 16; i < 64; ++i) {
            const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            const uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            const uint32_t ch = (e & f) ^ ((~e) & g);
            const uint32_t t1 = hh + S1 + ch + kK[i] + w[i];
            const uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const uint32_t t2 = S0 + maj;
            hh = g;
            g = f;
            f = e;
            e = d + t1;
            d = c;
            c = b;
            b = a;
            a = t1 + t2;
        }
        h[0] += a;
        h[1] += b;
        h[2] += c;
        h[3] += d;
        h[4] += e;
        h[5] += f;
        h[6] += g;
        h[7] += hh;
    }

    std::array<uint8_t, 32> digest{};
    for (int i = 0; i < 8; ++i) {
        digest[i * 4] = static_cast<uint8_t>((h[i] >> 24) & 0xFFu);
        digest[i * 4 + 1] = static_cast<uint8_t>((h[i] >> 16) & 0xFFu);
        digest[i * 4 + 2] = static_cast<uint8_t>((h[i] >> 8) & 0xFFu);
        digest[i * 4 + 3] = static_cast<uint8_t>(h[i] & 0xFFu);
    }
    return digest;
}

std::string EncodeBase64NoPad(const uint8_t* data, size_t len) {
    static constexpr char kAlphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((len * 4 + 2) / 3);
    size_t i = 0;
    while (i + 3 <= len) {
        const uint32_t v = (static_cast<uint32_t>(data[i]) << 16) | (static_cast<uint32_t>(data[i + 1]) << 8) | data[i + 2];
        out.push_back(kAlphabet[(v >> 18) & 63]);
        out.push_back(kAlphabet[(v >> 12) & 63]);
        out.push_back(kAlphabet[(v >> 6) & 63]);
        out.push_back(kAlphabet[v & 63]);
        i += 3;
    }
    if (i + 1 == len) {
        const uint32_t v = static_cast<uint32_t>(data[i]) << 16;
        out.push_back(kAlphabet[(v >> 18) & 63]);
        out.push_back(kAlphabet[(v >> 12) & 63]);
    } else if (i + 2 == len) {
        const uint32_t v = (static_cast<uint32_t>(data[i]) << 16) | (static_cast<uint32_t>(data[i + 1]) << 8);
        out.push_back(kAlphabet[(v >> 18) & 63]);
        out.push_back(kAlphabet[(v >> 12) & 63]);
        out.push_back(kAlphabet[(v >> 6) & 63]);
    }
    return out;
}

std::string Trim(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(0, 1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    return s;
}

std::string LowerAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string AlgorithmLabel(const std::string& keyType) {
    if (keyType == "ssh-ed25519") return "Ed25519";
    if (keyType == "ssh-rsa" || keyType.rfind("rsa-sha2-", 0) == 0) return "RSA";
    if (keyType.rfind("ecdsa-sha2-", 0) == 0) return "ECDSA";
    if (keyType == "sk-ssh-ed25519@openssh.com") return "Ed25519 (FIDO2)";
    if (keyType == "sk-ecdsa-sha2-nistp256@openssh.com") return "ECDSA (FIDO2)";
    if (keyType == "ssh-dss") return "DSA";
    return keyType;
}

bool IsRecognizedSshKeyType(const std::string& t) {
    return t.rfind("ssh-", 0) == 0 || t.rfind("ecdsa-sha2-", 0) == 0 || t.rfind("sk-ssh-", 0) == 0 ||
           t.rfind("sk-ecdsa-", 0) == 0 || t.rfind("rsa-sha2-", 0) == 0;
}

std::string ReadSmallFile(const std::filesystem::path& p, size_t maxBytes = 256 * 1024) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return {};
    std::string out;
    char buf[4096];
    while (out.size() < maxBytes && in) {
        in.read(buf, sizeof(buf));
        const std::streamsize got = in.gcount();
        if (got <= 0) break;
        const size_t take = std::min(static_cast<size_t>(got), maxBytes - out.size());
        out.append(buf, take);
    }
    return out;
}

bool ReadOpenSshString(const std::vector<uint8_t>& blob, size_t& pos, std::string& out) {
    if (pos + 4 > blob.size()) return false;
    const uint32_t len = (static_cast<uint32_t>(blob[pos]) << 24) | (static_cast<uint32_t>(blob[pos + 1]) << 16) |
                         (static_cast<uint32_t>(blob[pos + 2]) << 8) | blob[pos + 3];
    pos += 4;
    if (len > blob.size() - pos) return false;
    out.assign(reinterpret_cast<const char*>(blob.data() + pos), len);
    pos += len;
    return true;
}

std::string AlgorithmFromPrivateKey(const std::string& text) {
    if (text.find("-----BEGIN RSA PRIVATE KEY-----") != std::string::npos) return "RSA";
    if (text.find("-----BEGIN EC PRIVATE KEY-----") != std::string::npos) return "ECDSA";
    if (text.find("-----BEGIN DSA PRIVATE KEY-----") != std::string::npos) return "DSA";
    const size_t begin = text.find("-----BEGIN OPENSSH PRIVATE KEY-----");
    const size_t end = text.find("-----END OPENSSH PRIVATE KEY-----");
    if (begin != std::string::npos && end != std::string::npos && end > begin) {
        const size_t bodyStart = text.find('\n', begin);
        if (bodyStart != std::string::npos && bodyStart < end) {
            std::vector<uint8_t> blob;
            if (DecodeBase64(text.substr(bodyStart, end - bodyStart), blob) && blob.size() > 15 &&
                std::memcmp(blob.data(), "openssh-key-v1\0", 15) == 0) {
                size_t pos = 15;
                std::string cipher, kdf, kdfOpts;
                if (ReadOpenSshString(blob, pos, cipher) && ReadOpenSshString(blob, pos, kdf) &&
                    ReadOpenSshString(blob, pos, kdfOpts) && pos + 4 <= blob.size()) {
                    pos += 4;  // key count
                    std::string pubBlobStr;
                    if (ReadOpenSshString(blob, pos, pubBlobStr)) {
                        std::vector<uint8_t> pubBlob(pubBlobStr.begin(), pubBlobStr.end());
                        size_t p2 = 0;
                        std::string keyType;
                        if (ReadOpenSshString(pubBlob, p2, keyType)) return AlgorithmLabel(keyType);
                    }
                }
            }
        }
    }
    return "SSH Key";
}

// Quotes a single argument for Windows CommandLineToArgvW.
std::wstring QuoteWinArg(const std::wstring& arg) {
    if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos) return arg;
    std::wstring out = L"\"";
    size_t backslashes = 0;
    for (wchar_t c : arg) {
        if (c == L'\\') {
            ++backslashes;
        } else if (c == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
            out.push_back(L'"');
            backslashes = 0;
        } else {
            out.append(backslashes, L'\\');
            out.push_back(c);
            backslashes = 0;
        }
    }
    out.append(backslashes * 2, L'\\');
    out.push_back(L'"');
    return out;
}

#ifdef _WIN32
// Gives the private key file a protected DACL readable/writable only by the current user, as OpenSSH expects.
bool RestrictKeyPermissions(const std::wstring& path) {
    bool done = false;
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    DWORD needed = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &needed);
    std::vector<unsigned char> buf(needed);
    if (needed > 0 && GetTokenInformation(token, TokenUser, buf.data(), needed, &needed)) {
        const auto* user = reinterpret_cast<const TOKEN_USER*>(buf.data());
        EXPLICIT_ACCESSW ea{};
        ea.grfAccessPermissions = GENERIC_ALL;
        ea.grfAccessMode = SET_ACCESS;
        ea.grfInheritance = NO_INHERITANCE;
        ea.Trustee.TrusteeForm = TRUSTEE_IS_SID;
        ea.Trustee.TrusteeType = TRUSTEE_IS_USER;
        ea.Trustee.ptstrName = reinterpret_cast<LPWSTR>(user->User.Sid);
        PACL acl = nullptr;
        if (SetEntriesInAclW(1, &ea, nullptr, &acl) == ERROR_SUCCESS && acl) {
            std::wstring mutablePath = path;
            done = SetNamedSecurityInfoW(mutablePath.data(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,
                                         nullptr, nullptr, acl, nullptr) == ERROR_SUCCESS;
            LocalFree(acl);
        }
    }
    CloseHandle(token);
    return done;
}

// `environment`: "NAME=value" entries to set (over this process's own), or none.
bool RunHiddenProcess(std::wstring commandLine, std::string& output, DWORD& exitCode, std::string& error,
                      const std::vector<std::wstring>& environment = {}) {
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE readPipe = nullptr, writePipe = nullptr;
    if (!CreatePipe(&readPipe, &writePipe, &sa, 1 << 16)) {  // room for all it writes: it is read once it has ended
        error = "Couldn't create a pipe for ssh-keygen.";
        return false;
    }
    SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = writePipe;
    si.hStdError = writePipe;
    // Nothing to read from: with no terminal, ssh-keygen asks its askpass program rather than waiting on input.
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
    si.hStdInput = nul;

    // The environment: this process's, with `environment` set over it.
    std::vector<wchar_t> block;
    if (!environment.empty()) {
        std::vector<std::wstring> vars;
        if (wchar_t* env = GetEnvironmentStringsW()) {
            for (const wchar_t* p = env; *p; p += wcslen(p) + 1) vars.push_back(p);
            FreeEnvironmentStringsW(env);
        }
        for (const std::wstring& set : environment) {
            const std::wstring name = set.substr(0, set.find(L'=') + 1);
            vars.erase(std::remove_if(vars.begin(), vars.end(), [&](const std::wstring& v) {
                           return _wcsnicmp(v.c_str(), name.c_str(), name.size()) == 0;
                       }),
                       vars.end());
            vars.push_back(set);
        }
        for (const std::wstring& v : vars) block.insert(block.end(), v.c_str(), v.c_str() + v.size() + 1);
        block.push_back(L'\0');
    }

    PROCESS_INFORMATION pi{};
    const BOOL ok = CreateProcessW(nullptr, commandLine.data(), nullptr, nullptr, TRUE,
                                   CREATE_NO_WINDOW | (block.empty() ? 0 : CREATE_UNICODE_ENVIRONMENT),
                                   block.empty() ? nullptr : block.data(), nullptr, &si, &pi);
    SecureZeroMemory(commandLine.data(), commandLine.size() * sizeof(wchar_t));
    CloseHandle(writePipe);
    if (!block.empty()) SecureZeroMemory(block.data(), block.size() * sizeof(wchar_t));  // it can hold what askpass is let in with
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    if (!ok) {
        CloseHandle(readPipe);
        error = "Couldn't start ssh-keygen.exe. Make sure Windows' OpenSSH Client is installed.";
        return false;
    }
    // Until it ends (a minute at most), messages sent to this thread are handled: an askpass may be asking a window
    // of this thread. What it writes is small (-q), and read once it has ended.
    const ULONGLONG deadline = GetTickCount64() + 60000;
    for (;;) {
        const ULONGLONG now = GetTickCount64();
        if (now >= deadline) break;
        const DWORD r = MsgWaitForMultipleObjects(1, &pi.hProcess, FALSE, static_cast<DWORD>(deadline - now), QS_SENDMESSAGE);
        if (r != WAIT_OBJECT_0 + 1) break;
        MSG m;
        PeekMessageW(&m, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);  // handles the messages sent
    }
    if (WaitForSingleObject(pi.hProcess, 0) != WAIT_OBJECT_0) TerminateProcess(pi.hProcess, 1);
    char buf[1024];
    DWORD got = 0;
    while (ReadFile(readPipe, buf, sizeof(buf), &got, nullptr) && got > 0) output.append(buf, got);
    CloseHandle(readPipe);
    WaitForSingleObject(pi.hProcess, 5000);
    exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}
#endif

}  // namespace

bool DecodeBase64(const std::string& text, std::vector<uint8_t>& out) {
    out.clear();
    int val = 0, valb = -8;
    bool pad = false;
    for (unsigned char c : text) {
        if (std::isspace(c)) continue;
        if (c == '=') {
            pad = true;
            continue;
        }
        if (pad) return false;
        int d = -1;
        if (c >= 'A' && c <= 'Z') d = c - 'A';
        else if (c >= 'a' && c <= 'z') d = c - 'a' + 26;
        else if (c >= '0' && c <= '9') d = c - '0' + 52;
        else if (c == '+') d = 62;
        else if (c == '/') d = 63;
        else return false;
        val = (val << 6) + d;
        valb += 6;
        if (valb >= 0) {
            out.push_back(static_cast<uint8_t>((val >> valb) & 0xFF));
            valb -= 8;
        }
    }
    return !out.empty();
}

std::string Sha256Fingerprint(const std::vector<uint8_t>& blob) {
    const auto digest = Sha256Bytes(blob.data(), blob.size());
    return "SHA256:" + EncodeBase64NoPad(digest.data(), digest.size());
}

bool ParsePublicKeyLine(const std::string& line, PublicKeyParsed& out) {
    out = {};
    const std::string clean = Trim(line);
    if (clean.empty() || clean[0] == '#') return false;
    std::istringstream in(clean);
    std::string type, b64;
    if (!(in >> type >> b64) || !IsRecognizedSshKeyType(type)) return false;
    std::vector<uint8_t> blob;
    if (!DecodeBase64(b64, blob)) return false;
    std::string rest;
    std::getline(in, rest);
    out.keyType = type;
    out.algorithm = AlgorithmLabel(type);
    out.fingerprint = Sha256Fingerprint(blob);
    out.comment = Trim(rest);
    out.normalized = clean;
    return true;
}

bool LooksLikePrivateKey(const std::string& text) {
    return text.find("-----BEGIN OPENSSH PRIVATE KEY-----") != std::string::npos ||
           text.find("-----BEGIN RSA PRIVATE KEY-----") != std::string::npos ||
           text.find("-----BEGIN EC PRIVATE KEY-----") != std::string::npos ||
           text.find("-----BEGIN DSA PRIVATE KEY-----") != std::string::npos ||
           text.find("-----BEGIN PRIVATE KEY-----") != std::string::npos ||
           text.find("-----BEGIN ENCRYPTED PRIVATE KEY-----") != std::string::npos;
}

bool IsEncryptedPrivateKey(const std::string& text) {
    if (text.find("-----BEGIN ENCRYPTED PRIVATE KEY-----") != std::string::npos) return true;
    if (text.find("Proc-Type: 4,ENCRYPTED") != std::string::npos || text.find("DEK-Info:") != std::string::npos) return true;
    const size_t begin = text.find("-----BEGIN OPENSSH PRIVATE KEY-----");
    const size_t end = text.find("-----END OPENSSH PRIVATE KEY-----");
    if (begin == std::string::npos || end == std::string::npos || end <= begin) return false;
    const size_t bodyStart = text.find('\n', begin);
    if (bodyStart == std::string::npos || bodyStart >= end) return false;
    std::vector<uint8_t> blob;
    if (!DecodeBase64(text.substr(bodyStart, end - bodyStart), blob) || blob.size() <= 15) return false;
    if (std::memcmp(blob.data(), "openssh-key-v1\0", 15) != 0) return false;
    size_t pos = 15;
    std::string cipher, kdf;
    if (!ReadOpenSshString(blob, pos, cipher) || !ReadOpenSshString(blob, pos, kdf)) return false;
    return cipher != "none" || kdf != "none";
}

const char* SshKeyTypeCliName(SshKeyType type) {
    switch (type) {
        case SshKeyType::Ed25519: return "ed25519";
        case SshKeyType::Rsa4096: return "rsa";
        case SshKeyType::Ecdsa256: return "ecdsa";
        case SshKeyType::Ed25519Sk: return "ed25519-sk";
        case SshKeyType::EcdsaSk: return "ecdsa-sk";
    }
    return "ed25519";
}

const char* SshKeyTypeLabel(SshKeyType type) {
    switch (type) {
        case SshKeyType::Ed25519: return "Ed25519 (recommended)";
        case SshKeyType::Rsa4096: return "RSA (4096-bit)";
        case SshKeyType::Ecdsa256: return "ECDSA (256-bit)";
        case SshKeyType::Ed25519Sk: return "Ed25519 FIDO2 (hardware key)";
        case SshKeyType::EcdsaSk: return "ECDSA FIDO2 (hardware key)";
    }
    return "Ed25519 (recommended)";
}

std::string DefaultKeyNameForType(SshKeyType type) {
    switch (type) {
        case SshKeyType::Ed25519: return "id_ed25519";
        case SshKeyType::Rsa4096: return "id_rsa";
        case SshKeyType::Ecdsa256: return "id_ecdsa";
        case SshKeyType::Ed25519Sk: return "id_ed25519_sk";
        case SshKeyType::EcdsaSk: return "id_ecdsa_sk";
    }
    return "id_ed25519";
}

std::string ValidateKeyName(const std::string& name) {
    if (name.empty()) return "Enter a file name for the key.";
    if (name.size() > 120) return "The key name is too long.";
    if (name.front() == '-' || name.front() == '.' || name.front() == ' ' || name.back() == '.' || name.back() == ' ')
        return "The key name can't start with a hyphen, dot or space, or end with a dot or space.";
    if (name.find("..") != std::string::npos) return "The key name can't contain \"..\".";
    for (unsigned char c : name) {
        if (c < 0x20 || c == 0x7F) return "The key name can't contain control characters.";
        if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|')
            return "The key name has characters a file name can't have.";
    }
    const std::string lower = LowerAscii(name);
    if (lower.size() > 4 && lower.rfind(".pub") == lower.size() - 4)
        return "Give the private key's name, without \".pub\".";
    if (lower == "config" || lower == "known_hosts" || lower == "authorized_keys")
        return "That name is reserved by OpenSSH.";
    if (tn::IsDeviceName(lower)) return "That name is reserved by Windows.";
    return {};
}

std::string ValidateKeyComment(const std::string& comment) {
    if (comment.size() > 256) return "The comment is too long.";
    for (unsigned char c : comment)
        if (c < 0x20 || c == 0x7F) return "The comment can't contain control characters.";
    return {};
}

std::wstring BuildKeygenCommandLine(const SshKeySpec& spec, const std::wstring& outputPath, const std::string& passphrase) {
    if (!ValidateKeyName(spec.name).empty() || !ValidateKeyComment(spec.comment).empty() || outputPath.empty()) return {};
    std::vector<std::wstring> args = {L"ssh-keygen.exe", L"-q", L"-t", Utf8ToWide(SshKeyTypeCliName(spec.type))};
    if (spec.type == SshKeyType::Rsa4096) {
        args.push_back(L"-b");
        args.push_back(L"4096");
    } else if (spec.type == SshKeyType::Ecdsa256) {
        args.push_back(L"-b");
        args.push_back(L"256");
    }
    args.push_back(L"-C");
    args.push_back(Utf8ToWide(spec.comment));
    args.push_back(L"-f");
    args.push_back(outputPath);
    if (passphrase.empty()) {
        args.push_back(L"-N");
        args.push_back(L"");
    }
    std::wstring cmd;
    for (size_t i = 0; i < args.size(); ++i) {
        if (i > 0) cmd.push_back(L' ');
        cmd += QuoteWinArg(args[i]);
    }
    return cmd;
}

std::vector<KnownHostEntry> ParseKnownHosts(const std::string& text) {
    std::vector<KnownHostEntry> out;
    size_t pos = 0, lineNo = 0;
    while (pos <= text.size()) {
        const size_t nl = text.find('\n', pos);
        std::string line = nl == std::string::npos ? text.substr(pos) : text.substr(pos, nl - pos);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::string clean = Trim(line);
        if (!clean.empty() && clean[0] != '#') {
            std::istringstream in(clean);
            std::string first, hosts, keyType, b64;
            if (in >> first) {
                KnownHostEntry e;
                e.lineIndex = lineNo;
                if (first == "@cert-authority" || first == "@revoked") {
                    e.marker = first;
                    in >> hosts >> keyType >> b64;
                } else {
                    hosts = first;
                    in >> keyType >> b64;
                }
                std::vector<uint8_t> blob;
                if (!hosts.empty() && !keyType.empty() && !b64.empty() && DecodeBase64(b64, blob)) {
                    e.hosts = std::move(hosts);
                    e.hashed = e.hosts.rfind("|1|", 0) == 0;
                    e.keyType = std::move(keyType);
                    e.algorithm = AlgorithmLabel(e.keyType);
                    e.fingerprint = Sha256Fingerprint(blob);
                    out.push_back(std::move(e));
                }
            }
        }
        if (nl == std::string::npos) break;
        pos = nl + 1;
        ++lineNo;
    }
    return out;
}

std::string RemoveKnownHostLine(const std::string& text, size_t lineIndex) {
    std::string out;
    out.reserve(text.size());
    size_t pos = 0, lineNo = 0;
    while (pos <= text.size()) {
        const size_t nl = text.find('\n', pos);
        const size_t end = nl == std::string::npos ? text.size() : nl + 1;
        if (lineNo != lineIndex) out.append(text, pos, end - pos);
        if (nl == std::string::npos) break;
        pos = nl + 1;
        ++lineNo;
    }
    return out;
}

std::wstring DefaultSshDirectory() {
#ifdef _WIN32
    PWSTR home = nullptr;
    std::wstring path;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Profile, 0, nullptr, &home))) path = std::wstring(home) + L"\\.ssh";
    CoTaskMemFree(home);
    return path;
#else
    const char* home = std::getenv("HOME");
    return home ? Utf8ToWide(std::string(home) + "/.ssh") : std::wstring();
#endif
}

std::vector<SshKeyInfo> ListSshKeys(const std::wstring& sshDir) {
    namespace fs = std::filesystem;
    std::vector<SshKeyInfo> out;
    if (sshDir.empty()) return out;
    std::error_code ec;
    const fs::path dir(sshDir);
    if (!fs::is_directory(dir, ec)) return out;

    for (const auto& entry : fs::directory_iterator(dir, fs::directory_options::skip_permission_denied, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        const fs::path p = entry.path();
        const std::string name = WideToUtf8(p.filename().wstring());
        const std::string lower = LowerAscii(name);
        if (lower == "config" || lower == "known_hosts" || lower == "known_hosts.old" || lower == "authorized_keys") continue;
        if (lower.size() > 4 && lower.rfind(".pub") == lower.size() - 4) continue;
        const std::string content = ReadSmallFile(p, 64 * 1024);
        if (!LooksLikePrivateKey(content)) continue;

        SshKeyInfo info;
        info.name = name;
        info.privatePath = WideToUtf8(p.wstring());
        info.hasPrivate = true;
        info.encrypted = IsEncryptedPrivateKey(content);

        const fs::path pub = fs::path(p.wstring() + L".pub");
        if (fs::is_regular_file(pub, ec)) {
            PublicKeyParsed parsed;
            if (ParsePublicKeyLine(ReadSmallFile(pub, 32 * 1024), parsed)) {
                info.hasPublic = true;
                info.publicPath = WideToUtf8(pub.wstring());
                info.algorithm = parsed.algorithm;
                info.fingerprint = parsed.fingerprint;
                info.comment = parsed.comment;
                info.publicKey = parsed.normalized;
            }
        }
        if (info.algorithm.empty()) info.algorithm = AlgorithmFromPrivateKey(content);
        out.push_back(std::move(info));
    }
    std::sort(out.begin(), out.end(), [](const SshKeyInfo& a, const SshKeyInfo& b) {
        return LowerAscii(a.name) < LowerAscii(b.name);
    });
    return out;
}

bool ReadKnownHostsFile(const std::wstring& sshDir, std::vector<KnownHostEntry>& entries, std::string& error) {
    entries.clear();
    error.clear();
    if (sshDir.empty()) return true;
    const std::filesystem::path kh = std::filesystem::path(sshDir) / L"known_hosts";
    std::error_code ec;
    if (!std::filesystem::exists(kh, ec)) return true;
    std::ifstream in(kh, std::ios::binary);
    if (!in) {
        error = "Couldn't read known_hosts.";
        return false;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    entries = ParseKnownHosts(ss.str());
    return true;
}

bool RemoveKnownHostEntry(const std::wstring& sshDir, size_t lineIndex, std::string& error) {
    error.clear();
    if (sshDir.empty()) {
        error = "No .ssh directory.";
        return false;
    }
    const std::filesystem::path kh = std::filesystem::path(sshDir) / L"known_hosts";
    std::ifstream in(kh, std::ios::binary);
    if (!in) {
        error = "Couldn't open known_hosts.";
        return false;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    in.close();
    const std::string updated = RemoveKnownHostLine(ss.str(), lineIndex);
    const std::filesystem::path tmp = std::filesystem::path(kh.wstring() + L".tmp");
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) {
            error = "Couldn't write known_hosts.";
            return false;
        }
        out.write(updated.data(), static_cast<std::streamsize>(updated.size()));
        if (!out.good()) {
            error = "Couldn't finish writing known_hosts.";
            return false;
        }
    }
    std::error_code ec;
    std::filesystem::rename(tmp, kh, ec);
    if (ec) {
        // On Windows, std::filesystem::rename fails if target exists in some lib versions; overwrite directly.
        std::ofstream out(kh, std::ios::binary | std::ios::trunc);
        if (!out) {
            std::filesystem::remove(tmp, ec);
            error = "Couldn't update known_hosts.";
            return false;
        }
        out.write(updated.data(), static_cast<std::streamsize>(updated.size()));
        std::filesystem::remove(tmp, ec);
    }
    return true;
}

bool GenerateSshKey(const std::wstring& sshDir, const SshKeySpec& spec, const std::string& passphrase, std::string& error,
                    const std::vector<std::wstring>& askPassEnvironment) {
    error = ValidateKeyName(spec.name);
    if (!error.empty()) return false;
    error = ValidateKeyComment(spec.comment);
    if (!error.empty()) return false;
    if (sshDir.empty()) {
        error = "Couldn't locate the .ssh directory.";
        return false;
    }
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories(sshDir, ec);
    const fs::path dest = fs::path(sshDir) / Utf8ToWide(spec.name);
    if (fs::exists(dest, ec) || fs::exists(fs::path(dest.wstring() + L".pub"), ec)) {
        error = "A key named \"" + spec.name + "\" already exists.";
        return false;
    }
#ifndef _WIN32
    (void)passphrase;
    error = "Key generation via ssh-keygen is only implemented on Windows.";
    return false;
#else
    std::wstring cmd = BuildKeygenCommandLine(spec, dest.wstring(), passphrase);
    if (cmd.empty()) {
        error = "Couldn't build the ssh-keygen command.";
        return false;
    }
    if (!passphrase.empty() && askPassEnvironment.empty()) {
        error = "The passphrase can't be given to ssh-keygen safely here.";
        return false;
    }
    std::string out;
    DWORD exitCode = 1;
    if (!RunHiddenProcess(std::move(cmd), out, exitCode, error, askPassEnvironment)) return false;
    if (exitCode != 0) {
        error = Trim(out).empty() ? "ssh-keygen failed with exit code " + std::to_string(exitCode) + "." : Trim(out);
        return false;
    }
    RestrictKeyPermissions(dest.wstring());
    return true;
#endif
}

bool ImportSshKey(const std::wstring& sshDir, const std::wstring& sourcePrivatePath, const std::string& destName,
                  std::string& error) {
    error = ValidateKeyName(destName);
    if (!error.empty()) return false;
    if (sshDir.empty()) {
        error = "Couldn't locate the .ssh directory.";
        return false;
    }
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path src(sourcePrivatePath);
    if (!fs::is_regular_file(src, ec)) {
        error = "The chosen key file doesn't exist.";
        return false;
    }
    const std::string content = ReadSmallFile(src, 128 * 1024);
    if (!LooksLikePrivateKey(content)) {
        error = "That file doesn't look like an SSH private key.";
        return false;
    }
    fs::create_directories(sshDir, ec);
    const fs::path dest = fs::path(sshDir) / Utf8ToWide(destName);
    if (fs::exists(dest, ec)) {
        error = "A key named \"" + destName + "\" already exists in .ssh.";
        return false;
    }
#ifdef _WIN32
    // Only this user can read it from before the key is in it.
    const HANDLE made = CreateFileW(dest.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (made != INVALID_HANDLE_VALUE) CloseHandle(made);
    bool copied = made != INVALID_HANDLE_VALUE && RestrictKeyPermissions(dest.wstring());
    if (copied) {
        std::ofstream out(dest, std::ios::binary | std::ios::trunc);
        copied = out.write(content.data(), static_cast<std::streamsize>(content.size())) && out.flush();
    }
    if (!copied && made != INVALID_HANDLE_VALUE) fs::remove(dest, ec);
#else
    const bool copied = fs::copy_file(src, dest, fs::copy_options::none, ec);
#endif
    if (!copied) {
        error = "Couldn't copy the key file into .ssh, readable only by you.";
        return false;
    }
    // Copy a matching .pub file if present beside the imported private key.
    const fs::path srcPub(src.wstring() + L".pub");
    const fs::path destPub(dest.wstring() + L".pub");
    if (fs::is_regular_file(srcPub, ec) && !fs::exists(destPub, ec)) {
        fs::copy_file(srcPub, destPub, fs::copy_options::none, ec);
    }
#ifdef _WIN32
    // If no .pub came with an unencrypted private key, derive it via ssh-keygen -y so the fingerprint is shown.
    if (!fs::exists(destPub, ec) && !IsEncryptedPrivateKey(content)) {
        std::string pubOut, runErr;
        DWORD code = 1;
        std::wstring cmd = L"ssh-keygen.exe -y -f " + QuoteWinArg(dest.wstring());
        if (RunHiddenProcess(std::move(cmd), pubOut, code, runErr) && code == 0) {
            PublicKeyParsed parsed;
            if (ParsePublicKeyLine(pubOut, parsed)) {
                std::ofstream out(destPub, std::ios::binary | std::ios::trunc);
                out << parsed.normalized << "\n";
            }
        }
    }
#endif
    return true;
}

bool DeleteSshKey(const SshKeyInfo& key, std::string& error) {
    error.clear();
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!key.privatePath.empty()) {
        fs::remove(Utf8ToWide(key.privatePath), ec);
        if (ec) {
            error = "Couldn't delete " + key.name + ".";
            return false;
        }
    }
    if (!key.publicPath.empty()) fs::remove(Utf8ToWide(key.publicPath), ec);
    return true;
}

}  // namespace tn
