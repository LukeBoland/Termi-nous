#include "FtpClient.h"

#define CERT_CHAIN_PARA_HAS_EXTRA_FIELDS  // dwUrlRetrievalTimeout

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#define SECURITY_WIN32
#include <schannel.h>
#include <security.h>
#include <wincrypt.h>

#include <chrono>
#include <cstring>
#include <ctime>
#include <fstream>

#include "FileNames.h"
#include "Utf.h"

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "secur32.lib")
#pragma comment(lib, "crypt32.lib")

namespace tn::ftp {

namespace {

constexpr DWORD kTimeoutMs = 30000;
constexpr size_t kChunk = 64 * 1024;
constexpr DWORD kIscFlags = ISC_REQ_SEQUENCE_DETECT | ISC_REQ_REPLAY_DETECT | ISC_REQ_CONFIDENTIALITY |
                            ISC_REQ_EXTENDED_ERROR | ISC_REQ_ALLOCATE_MEMORY | ISC_REQ_STREAM |
                            ISC_REQ_MANUAL_CRED_VALIDATION;

std::string SystemMessage(int code) {
    wchar_t* text = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
                   static_cast<DWORD>(code), 0, reinterpret_cast<wchar_t*>(&text), 0, nullptr);
    std::string out = text ? WideToUtf8(text) : "error " + std::to_string(code);
    if (text) LocalFree(text);
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r' || out.back() == '.')) out.pop_back();
    return out;
}

struct WinsockStarted {
    WinsockStarted() {
        WSADATA data;
        ok = WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }
    ~WinsockStarted() {
        if (ok) WSACleanup();
    }
    bool ok = false;
};

SOCKET ConnectTo(const std::string& host, int port, std::string& error) {
    addrinfoW hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    addrinfoW* found = nullptr;
    if (GetAddrInfoW(Utf8ToWide(host).c_str(), std::to_wstring(port).c_str(), &hints, &found) != 0 || !found) {
        error = host + " couldn't be found";
        return INVALID_SOCKET;
    }
    SOCKET s = INVALID_SOCKET;
    int lastError = 0;
    for (addrinfoW* a = found; a; a = a->ai_next) {
        s = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (s == INVALID_SOCKET) continue;
        if (connect(s, a->ai_addr, static_cast<int>(a->ai_addrlen)) == 0) break;
        lastError = WSAGetLastError();
        closesocket(s);
        s = INVALID_SOCKET;
    }
    FreeAddrInfoW(found);
    if (s == INVALID_SOCKET) {
        error = "Couldn't connect to " + host + " on port " + std::to_string(port) + ": " + SystemMessage(lastError);
        return INVALID_SOCKET;
    }
    const DWORD timeout = kTimeoutMs;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
    return s;
}

// The address the control connection reached, for PASV replies (whose own address may be a private one behind NAT,
// or another host altogether).
std::string PeerAddress(SOCKET s) {
    sockaddr_storage addr{};
    int len = sizeof(addr);
    if (getpeername(s, reinterpret_cast<sockaddr*>(&addr), &len) != 0) return {};
    wchar_t text[64] = {};
    DWORD size = 64;
    if (WSAAddressToStringW(reinterpret_cast<sockaddr*>(&addr), len, nullptr, text, &size) != 0) return {};
    std::wstring t = text;
    // "[::1]:21" or "1.2.3.4:21": the address alone.
    if (!t.empty() && t[0] == L'[') return WideToUtf8(t.substr(1, t.find(L']') - 1));
    return WideToUtf8(t.substr(0, t.rfind(L':')));
}

std::string CertificateProblem(DWORD code) {
    switch (code) {
        case static_cast<DWORD>(CERT_E_UNTRUSTEDROOT):
        case static_cast<DWORD>(CERT_E_CHAINING): return "it isn't from an authority Windows trusts";
        case static_cast<DWORD>(CERT_E_CN_NO_MATCH): return "it is for another name";
        case static_cast<DWORD>(CERT_E_EXPIRED): return "it has expired, or isn't valid yet";
        case static_cast<DWORD>(CRYPT_E_REVOKED): return "it has been revoked";
        default: return "Windows doesn't accept it (" + SystemMessage(static_cast<int>(code)) + ")";
    }
}

}  // namespace

// A socket, with TLS over it once Secure has been called.
struct Client::Channel {
    SOCKET s = INVALID_SOCKET;
    CredHandle* cred = nullptr;
    CtxtHandle ctx{};
    bool secure = false;
    bool closed = false;  // the other end said it is done (close_notify)
    std::wstring host;
    SecPkgContext_StreamSizes sizes{};
    std::string encrypted;  // received, not yet decrypted
    std::string plain;      // decrypted, not yet read

    ~Channel() {
        if (secure) DeleteSecurityContext(&ctx);
        if (s != INVALID_SOCKET) closesocket(s);
    }

    bool SendRaw(const char* data, size_t size) {
        while (size > 0) {
            const int n = send(s, data, static_cast<int>(size < kChunk ? size : kChunk), 0);
            if (n <= 0) return false;
            data += n;
            size -= static_cast<size_t>(n);
        }
        return true;
    }

    // Reads more from the socket onto `encrypted`: false at the end or on an error.
    bool ReceiveRaw() {
        char buf[16384];
        const int n = recv(s, buf, sizeof(buf), 0);
        if (n <= 0) return false;
        encrypted.append(buf, static_cast<size_t>(n));
        return true;
    }

    void SendToken(SecBuffer& out) {
        if (out.pvBuffer && out.cbBuffer) SendRaw(static_cast<const char*>(out.pvBuffer), out.cbBuffer);
        if (out.pvBuffer) FreeContextBuffer(out.pvBuffer);
        out.pvBuffer = nullptr;
        out.cbBuffer = 0;
    }

    // The TLS handshake, as a client of `host`.
    bool Secure(CredHandle* credentials, const std::wstring& name, std::string& error) {
        cred = credentials;
        host = name;
        SecBuffer out{0, SECBUFFER_TOKEN, nullptr};
        SecBufferDesc outDesc{SECBUFFER_VERSION, 1, &out};
        DWORD attrs = 0;
        SECURITY_STATUS st = InitializeSecurityContextW(cred, nullptr, host.data(), kIscFlags, 0, 0, nullptr, 0, &ctx,
                                                        &outDesc, &attrs, nullptr);
        if (st != SEC_I_CONTINUE_NEEDED) {
            error = "TLS couldn't start: " + SystemMessage(st);
            return false;
        }
        secure = true;  // the context exists, to be deleted
        SendToken(out);
        bool needMore = true;
        int rounds = 0;
        for (;;) {
            // Far more than any handshake takes: a server could go on for ever.
            if (++rounds > 1000 || encrypted.size() > (1u << 20)) {
                error = "The server didn't finish the TLS handshake";
                return false;
            }
            if (needMore && !ReceiveRaw()) {
                error = "The server closed the connection during the TLS handshake";
                return false;
            }
            SecBuffer in[2] = {{static_cast<unsigned long>(encrypted.size()), SECBUFFER_TOKEN, encrypted.data()},
                               {0, SECBUFFER_EMPTY, nullptr}};
            SecBufferDesc inDesc{SECBUFFER_VERSION, 2, in};
            out = {0, SECBUFFER_TOKEN, nullptr};
            st = InitializeSecurityContextW(cred, &ctx, host.data(), kIscFlags, 0, 0, &inDesc, 0, nullptr, &outDesc,
                                            &attrs, nullptr);
            if (st == SEC_E_INCOMPLETE_MESSAGE) {
                needMore = true;
                continue;
            }
            if (st == SEC_E_OK || st == SEC_I_CONTINUE_NEEDED || (FAILED(st) && (attrs & ISC_RET_EXTENDED_ERROR)))
                SendToken(out);
            else if (out.pvBuffer)
                FreeContextBuffer(out.pvBuffer);
            if (st == SEC_E_OK || st == SEC_I_CONTINUE_NEEDED || st == SEC_I_INCOMPLETE_CREDENTIALS) {
                // What wasn't used belongs to the next message.
                if (in[1].BufferType == SECBUFFER_EXTRA && in[1].cbBuffer > 0)
                    encrypted = encrypted.substr(encrypted.size() - in[1].cbBuffer);
                else if (st != SEC_I_INCOMPLETE_CREDENTIALS)
                    encrypted.clear();
                if (st == SEC_E_OK) break;
                needMore = encrypted.empty();
                continue;
            }
            error = "The TLS handshake failed: " + SystemMessage(st);
            return false;
        }
        if (QueryContextAttributesW(&ctx, SECPKG_ATTR_STREAM_SIZES, &sizes) != SEC_E_OK) {
            error = "TLS couldn't start";
            return false;
        }
        return true;
    }

    bool Send(const std::string& data) { return Send(data.data(), data.size()); }

    bool Send(const char* data, size_t size) {
        if (!secure) return SendRaw(data, size);
        std::string buf;
        while (size > 0) {
            const size_t n = size < sizes.cbMaximumMessage ? size : sizes.cbMaximumMessage;
            buf.assign(sizes.cbHeader + n + sizes.cbTrailer, '\0');
            std::memcpy(buf.data() + sizes.cbHeader, data, n);
            SecBuffer b[4] = {{sizes.cbHeader, SECBUFFER_STREAM_HEADER, buf.data()},
                              {static_cast<unsigned long>(n), SECBUFFER_DATA, buf.data() + sizes.cbHeader},
                              {sizes.cbTrailer, SECBUFFER_STREAM_TRAILER, buf.data() + sizes.cbHeader + n},
                              {0, SECBUFFER_EMPTY, nullptr}};
            SecBufferDesc desc{SECBUFFER_VERSION, 4, b};
            if (EncryptMessage(&ctx, 0, &desc, 0) != SEC_E_OK) return false;
            if (!SendRaw(buf.data(), b[0].cbBuffer + b[1].cbBuffer + b[2].cbBuffer)) return false;
            data += n;
            size -= n;
        }
        return true;
    }

    // Up to `size` bytes: 0 at the end, -1 on an error.
    int Receive(char* out, size_t size) {
        if (!secure) {
            const int n = recv(s, out, static_cast<int>(size), 0);
            return n < 0 ? -1 : n;
        }
        while (plain.empty()) {
            if (closed) return 0;
            if (!encrypted.empty()) {
                SecBuffer b[4] = {{static_cast<unsigned long>(encrypted.size()), SECBUFFER_DATA, encrypted.data()},
                                  {0, SECBUFFER_EMPTY, nullptr},
                                  {0, SECBUFFER_EMPTY, nullptr},
                                  {0, SECBUFFER_EMPTY, nullptr}};
                SecBufferDesc desc{SECBUFFER_VERSION, 4, b};
                const SECURITY_STATUS st = DecryptMessage(&ctx, &desc, 0, nullptr);
                if (st == SEC_E_OK || st == SEC_I_CONTEXT_EXPIRED || st == SEC_I_RENEGOTIATE) {
                    std::string extra;
                    for (const SecBuffer& x : b) {
                        // Only a decrypted record holds data: at the end (close_notify), the buffer is still the
                        // record as it came.
                        if (st == SEC_E_OK && x.BufferType == SECBUFFER_DATA && x.cbBuffer)
                            plain.append(static_cast<const char*>(x.pvBuffer), x.cbBuffer);
                        if (x.BufferType == SECBUFFER_EXTRA && x.cbBuffer)
                            extra.assign(static_cast<const char*>(x.pvBuffer), x.cbBuffer);
                    }
                    encrypted = std::move(extra);
                    if (st == SEC_I_CONTEXT_EXPIRED) closed = true;
                    if (st == SEC_I_RENEGOTIATE && !Renegotiate()) return -1;
                    continue;
                }
                if (st != SEC_E_INCOMPLETE_MESSAGE) return -1;
            }
            if (!ReceiveRaw()) return encrypted.empty() ? 0 : -1;
        }
        const size_t n = plain.size() < size ? plain.size() : size;
        std::memcpy(out, plain.data(), n);
        plain.erase(0, n);
        return static_cast<int>(n);
    }

    // The server asked for more handshake (TLS 1.3's tickets, or a renegotiation): carried on with what is left.
    bool Renegotiate() {
        for (int rounds = 0; rounds < 16; ++rounds) {
            SecBuffer in[2] = {{static_cast<unsigned long>(encrypted.size()), SECBUFFER_TOKEN, encrypted.data()},
                               {0, SECBUFFER_EMPTY, nullptr}};
            SecBufferDesc inDesc{SECBUFFER_VERSION, 2, in};
            SecBuffer out{0, SECBUFFER_TOKEN, nullptr};
            SecBufferDesc outDesc{SECBUFFER_VERSION, 1, &out};
            DWORD attrs = 0;
            const SECURITY_STATUS st = InitializeSecurityContextW(cred, &ctx, host.data(), kIscFlags, 0, 0, &inDesc, 0,
                                                                  nullptr, &outDesc, &attrs, nullptr);
            SendToken(out);
            if (st == SEC_E_INCOMPLETE_MESSAGE) {
                if (!ReceiveRaw()) return false;
                continue;
            }
            if (in[1].BufferType == SECBUFFER_EXTRA && in[1].cbBuffer > 0)
                encrypted = encrypted.substr(encrypted.size() - in[1].cbBuffer);
            else
                encrypted.clear();
            if (st == SEC_E_OK) return true;
            if (st != SEC_I_CONTINUE_NEEDED) return false;
            if (encrypted.empty() && !ReceiveRaw()) return false;
        }
        return false;
    }

    // Says it is done (TLS's close_notify), then stops sending.
    void Close() {
        if (secure && !closed) {
            DWORD type = SCHANNEL_SHUTDOWN;
            SecBuffer b{sizeof(type), SECBUFFER_TOKEN, &type};
            SecBufferDesc desc{SECBUFFER_VERSION, 1, &b};
            if (ApplyControlToken(&ctx, &desc) == SEC_E_OK) {
                SecBuffer out{0, SECBUFFER_TOKEN, nullptr};
                SecBufferDesc outDesc{SECBUFFER_VERSION, 1, &out};
                DWORD attrs = 0;
                InitializeSecurityContextW(cred, &ctx, host.data(), kIscFlags, 0, 0, nullptr, 0, nullptr, &outDesc,
                                           &attrs, nullptr);
                SendToken(out);
            }
        }
        if (s != INVALID_SOCKET) shutdown(s, SD_SEND);
    }

    // The server's certificate: whether Windows trusts it for the host (with why not), and its SHA-256 fingerprint.
    bool CheckCertificate(std::string& problem, std::string& fingerprint) {
        PCCERT_CONTEXT cert = nullptr;
        if (QueryContextAttributesW(&ctx, SECPKG_ATTR_REMOTE_CERT_CONTEXT, &cert) != SEC_E_OK || !cert) {
            problem = "the server sent no certificate";
            return false;
        }
        BYTE hash[32] = {};
        DWORD hashSize = sizeof(hash);
        if (CertGetCertificateContextProperty(cert, CERT_SHA256_HASH_PROP_ID, hash, &hashSize))
            fingerprint = FormatFingerprint(hash, hashSize);
        char serverAuth[] = szOID_PKIX_KP_SERVER_AUTH;
        LPSTR usages[] = {serverAuth};
        CERT_CHAIN_PARA para{};
        para.cbSize = sizeof(para);
        para.dwUrlRetrievalTimeout = 5000;
        para.RequestedUsage.dwType = USAGE_MATCH_TYPE_OR;
        para.RequestedUsage.Usage.cUsageIdentifier = 1;
        para.RequestedUsage.Usage.rgpszUsageIdentifier = usages;
        PCCERT_CHAIN_CONTEXT chain = nullptr;
        bool trusted = false;
        if (CertGetCertificateChain(nullptr, cert, nullptr, cert->hCertStore, &para, CERT_CHAIN_REVOCATION_CHECK_CHAIN_EXCLUDE_ROOT, nullptr, &chain)) {
            HTTPSPolicyCallbackData https{};
            https.cbStruct = sizeof(https);
            https.dwAuthType = AUTHTYPE_SERVER;
            https.pwszServerName = host.data();
            CERT_CHAIN_POLICY_PARA policy{};
            policy.cbSize = sizeof(policy);
            policy.pvExtraPolicyPara = &https;
            // One that was revoked is refused; not being able to find out (offline, or a server's own authority) isn't.
            policy.dwFlags = CERT_CHAIN_POLICY_IGNORE_ALL_REV_UNKNOWN_FLAGS;
            CERT_CHAIN_POLICY_STATUS status{};
            status.cbSize = sizeof(status);
            if (CertVerifyCertificateChainPolicy(CERT_CHAIN_POLICY_SSL, chain, &policy, &status)) {
                trusted = status.dwError == 0;
                if (!trusted) problem = CertificateProblem(status.dwError);
            }
            CertFreeCertificateChain(chain);
        } else {
            problem = "its chain couldn't be checked";
        }
        CertFreeCertificateContext(cert);
        return trusted;
    }
};

namespace {
WinsockStarted& Winsock() {
    static WinsockStarted w;
    return w;
}
}  // namespace

namespace {
// Folders within folders without end, as a server could make up.
bool TooDeep(const std::string& path) { return std::count(path.begin(), path.end(), '/') > 200; }
}  // namespace

Client::Client() = default;

Client::~Client() {
    Quit();
    if (credentials_) {
        FreeCredentialsHandle(static_cast<CredHandle*>(credentials_));
        delete static_cast<CredHandle*>(credentials_);
    }
}

bool Client::connected() const { return control_ != nullptr; }

bool Client::Fail(const std::string& message, std::string& error) {
    error = message;
    return false;
}

void Client::Abort() {
    aborted_ = true;
    std::lock_guard<std::mutex> lock(abortLock_);
    if (data_ && data_->s != INVALID_SOCKET) shutdown(data_->s, SD_BOTH);
    if (control_ && control_->s != INVALID_SOCKET) shutdown(control_->s, SD_BOTH);
}

void Client::Quit() {
    if (control_ && !aborted_) {
        Reply r;
        std::string error;
        Command("QUIT", r, error);
        if (control_) control_->Close();  // gone if the server had closed the connection already
    }
    std::lock_guard<std::mutex> lock(abortLock_);
    control_.reset();
    pending_.clear();
    reader_ = ReplyReader();
}

bool Client::ReadReply(Reply& reply, std::string& error) {
    size_t received = 0;  // of this reply: one of many lines may never end
    for (;;) {
        const size_t eol = pending_.find('\n');
        if (eol != std::string::npos) {
            std::string line = pending_.substr(0, eol);
            pending_.erase(0, eol + 1);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (reader_.Feed(line, reply)) {
                if (reply.code == 421) {  // the server is closing the connection
                    error = "The server closed the connection: " + reply.text;
                    std::lock_guard<std::mutex> lock(abortLock_);
                    control_.reset();
                    return false;
                }
                return true;
            }
            continue;
        }
        if (pending_.size() > 64 * 1024 || received > 1024 * 1024) {
            std::lock_guard<std::mutex> lock(abortLock_);
            control_.reset();  // the rest of it would be read as the replies to later commands
            return Fail("The server's reply was too long", error);
        }
        char buf[4096];
        const int n = control_ ? control_->Receive(buf, sizeof(buf)) : -1;
        if (n <= 0) {
            std::lock_guard<std::mutex> lock(abortLock_);
            control_.reset();
            return Fail(aborted_ ? "Stopped" : "The connection to the server was lost", error);
        }
        pending_.append(buf, static_cast<size_t>(n));
        received += static_cast<size_t>(n);
    }
}

bool Client::Command(const std::string& line, Reply& reply, std::string& error) {
    if (!control_) return Fail("Not connected", error);
    if (line.find_first_of("\r\n") != std::string::npos) return Fail("A name can't hold a line break", error);
    if (!control_->Send(line + "\r\n")) {
        std::lock_guard<std::mutex> lock(abortLock_);
        control_.reset();
        return Fail(aborted_ ? "Stopped" : "The connection to the server was lost", error);
    }
    return ReadReply(reply, error);
}

bool Client::Expect(const std::string& line, int firstDigit, std::string& error, Reply* out) {
    Reply r;
    if (!Command(line, r, error)) return false;
    if (out) *out = r;
    if (r.code / 100 == firstDigit) return true;
    return Fail("The server said: " + std::to_string(r.code) + " " + r.text, error);
}

bool Client::Connect(const Site& site, const std::string& password, std::string& error) {
    Quit();
    aborted_ = false;
    failure_ = Failure::kOther;
    fingerprint_.clear();
    windowsTrusted_ = false;
    site_ = site;
    tls_ = site.security != Security::kNone;
    if (!Winsock().ok) return Fail("Windows' networking couldn't start", error);
    if (tls_ && !credentials_) {
        auto* cred = new CredHandle{};
        SCHANNEL_CRED sc{};
        sc.dwVersion = SCHANNEL_CRED_VERSION;
        sc.dwFlags = SCH_CRED_MANUAL_CRED_VALIDATION | SCH_CRED_NO_DEFAULT_CREDS | SCH_USE_STRONG_CRYPTO;
        TimeStamp expiry;
        if (AcquireCredentialsHandleW(nullptr, const_cast<wchar_t*>(UNISP_NAME_W), SECPKG_CRED_OUTBOUND, nullptr, &sc,
                                      nullptr, nullptr, cred, &expiry) != SEC_E_OK) {
            delete cred;
            return Fail("TLS isn't available", error);
        }
        credentials_ = cred;
    }
    auto channel = std::make_unique<Channel>();
    channel->s = ConnectTo(site.host, site.port, error);
    if (channel->s == INVALID_SOCKET) return false;
    {
        std::lock_guard<std::mutex> lock(abortLock_);
        control_ = std::move(channel);
    }
    const std::wstring host = Utf8ToWide(site.host);
    auto secure = [&]() {
        if (!control_->Secure(static_cast<CredHandle*>(credentials_), host, error)) return false;
        std::string problem;
        windowsTrusted_ = control_->CheckCertificate(problem, fingerprint_);
        if (windowsTrusted_ || (!fingerprint_.empty() && fingerprint_ == site.certificate)) return true;
        failure_ = Failure::kUntrustedCertificate;
        error = "The server's certificate isn't trusted: " + problem + ".";
        return false;
    };
    if (site.security == Security::kImplicitTls && !secure()) {
        Quit();
        return false;
    }
    Reply r;
    if (!ReadReply(r, error)) return false;
    if (r.code != 220) {
        Quit();
        return Fail("The server said: " + std::to_string(r.code) + " " + r.text, error);
    }
    if (site.security == Security::kExplicitTls) {
        if (!Command("AUTH TLS", r, error)) return false;
        if (r.code != 234) {
            Quit();
            return Fail("The server doesn't offer TLS (it said " + std::to_string(r.code) + " " + r.text +
                            "). Choose plain FTP for this site only if you accept that the password and files cross "
                            "the network unprotected.",
                        error);
        }
        // Anything sent along with that answer came unprotected: it must not count as said over TLS.
        if (!pending_.empty()) {
            Quit();
            return Fail("The server sent more than its answer before TLS started, which may be an attempt to tamper with "
                        "the connection", error);
        }
        if (!secure()) {
            Quit();
            return false;
        }
    }
    const std::string user = site.user.empty() ? "anonymous" : site.user;
    if (!Command("USER " + user, r, error)) return false;
    if (r.code == 331 || r.code == 332) {
        std::string pass = password.empty() && site.user.empty() ? "anonymous@" : password;
        std::string line = "PASS " + pass;
        const bool sent = Command(line, r, error);
        SecureZeroMemory(line.data(), line.size());
        SecureZeroMemory(pass.data(), pass.size());
        if (!sent) return false;
    }
    if (r.code != 230 && r.code != 202) {
        failure_ = r.code == 530 ? Failure::kLogin : Failure::kOther;
        Quit();
        return Fail(r.code == 530 ? "The server refused the user name or password (" + r.text + ")"
                                  : "The server said: " + std::to_string(r.code) + " " + r.text,
                    error);
    }
    if (tls_) {
        if (!Expect("PBSZ 0", 2, error) || !Expect("PROT P", 2, error)) {
            Quit();
            return false;
        }
    }
    mlsd_ = false;
    if (Command("FEAT", r, error) && r.code == 211) {
        for (const std::string& f : ParseFeatures(r.text)) {
            if (f == "MLST") mlsd_ = true;
            if (f == "UTF8") Command("OPTS UTF8 ON", r, error);
        }
    }
    if (!control_ || !Expect("TYPE I", 2, error)) {
        Quit();
        return false;
    }
    home_ = "/";
    if (Command("PWD", r, error) && r.code == 257) {
        const std::string pwd = ParsePwd(r.text);
        if (!pwd.empty()) home_ = pwd;
    }
    if (!control_) return false;
    failure_ = Failure::kNone;
    return true;
}

bool Client::OpenData(std::unique_ptr<Channel>& data, std::string& error) {
    Reply r;
    std::string host;
    int port = 0;
    if (!Command("EPSV", r, error)) return false;
    if (r.code == 229 && ParseEpsv(r.text, port)) {
        host = PeerAddress(control_->s);
    } else {
        if (!Command("PASV", r, error)) return false;
        std::string given;
        if (r.code != 227 || !ParsePasv(r.text, given, port))
            return Fail("The server won't open a data connection: " + std::to_string(r.code) + " " + r.text, error);
        // Its own address, not the one it gave: that is often a private one, or could send the data elsewhere.
        host = PeerAddress(control_->s);
    }
    if (host.empty()) return Fail("The server's address couldn't be read", error);
    data = std::make_unique<Channel>();
    data->s = ConnectTo(host, port, error);
    if (data->s == INVALID_SOCKET) {
        data.reset();
        return false;
    }
    std::lock_guard<std::mutex> lock(abortLock_);
    data_ = data.get();
    return true;
}

bool Client::StartTransfer(const std::string& command, std::unique_ptr<Channel>& data, std::string& error) {
    if (!OpenData(data, error)) return false;
    Reply r;
    if (!Command(command, r, error) || (r.code != 150 && r.code != 125)) {
        if (control_ && r.code) error = "The server said: " + std::to_string(r.code) + " " + r.text;
        std::lock_guard<std::mutex> lock(abortLock_);
        data_ = nullptr;
        data.reset();
        return false;
    }
    if (tls_) {
        std::string tlsError;
        if (!data->Secure(static_cast<CredHandle*>(credentials_), Utf8ToWide(site_.host), tlsError)) {
            FinishTransfer(data, true, error);
            return Fail("On the data connection: " + tlsError, error);
        }
        // The data connection must reach the same server as the control connection.
        std::string problem, fingerprint;
        data->CheckCertificate(problem, fingerprint);
        if (fingerprint != fingerprint_) {
            FinishTransfer(data, true, error);
            return Fail("The data connection's certificate isn't the server's", error);
        }
    }
    return true;
}

bool Client::FinishTransfer(std::unique_ptr<Channel>& data, bool cancelled, std::string& error) {
    // Stopping part of the way: ABOR first, so that the server ends the transfer itself rather than finding its data
    // connection gone (which some servers, with TLS, take as the end of the whole session).
    const bool abort = cancelled && control_ && !aborted_ && control_->Send(std::string("ABOR\r\n"));
    if (data) data->Close();
    {
        std::lock_guard<std::mutex> lock(abortLock_);
        data_ = nullptr;
        data.reset();
    }
    if (aborted_) {  // its sockets were shut: nothing more can come of it
        std::lock_guard<std::mutex> lock(abortLock_);
        control_.reset();
    }
    if (!control_) return false;
    Reply r;
    if (cancelled) {
        // The transfer's answer (426 or 226) and ABOR's, however many there are: NOOP's answer comes after them all.
        std::string ignored;
        if (!abort || !control_->Send(std::string("NOOP\r\n"))) return false;
        for (int i = 0; i < 6; ++i)
            if (!ReadReply(r, ignored) || r.code == 200) break;
        return false;
    }
    if (!ReadReply(r, error)) return false;
    if (r.code / 100 != 2) return Fail("The server said: " + std::to_string(r.code) + " " + r.text, error);
    return true;
}

bool Client::List(const std::string& folder, std::vector<Entry>& out, std::string& error) {
    if (!SafeArgument(folder)) return Fail("That folder's name can't be sent", error);
    std::unique_ptr<Channel> data;
    if (!StartTransfer((mlsd_ ? "MLSD " : "LIST -a ") + folder, data, error)) {
        // Some servers take no options after LIST.
        if (mlsd_ || !control_ || !StartTransfer("LIST " + folder, data, error)) return false;
    }
    std::string text;
    char buf[16384];
    for (;;) {
        const int n = data->Receive(buf, sizeof(buf));
        if (n < 0) {
            FinishTransfer(data, true, error);
            return Fail(aborted_ ? "Stopped" : "The listing was cut off", error);
        }
        if (n == 0) break;
        text.append(buf, static_cast<size_t>(n));
        if (text.size() > 64 * 1024 * 1024) {
            FinishTransfer(data, true, error);
            return Fail("The listing is too long", error);
        }
    }
    if (!FinishTransfer(data, false, error)) return false;
    out = ParseListing(text, mlsd_, static_cast<int64_t>(std::time(nullptr)));
    return true;
}

bool Client::MakeFolder(const std::string& path, std::string& error) {
    if (!SafeArgument(path)) return Fail("That name can't be sent", error);
    return Expect("MKD " + path, 2, error);
}

bool Client::RemoveFile(const std::string& path, std::string& error) {
    if (!SafeArgument(path)) return Fail("That name can't be sent", error);
    return Expect("DELE " + path, 2, error);
}

bool Client::RemoveFolder(const std::string& path, std::string& error) {
    if (!SafeArgument(path)) return Fail("That name can't be sent", error);
    return Expect("RMD " + path, 2, error);
}

bool Client::RemoveTree(const std::string& path, std::string& error) {
    if (TooDeep(path)) return Fail("The folders are nested too deeply", error);
    std::vector<Entry> entries;
    if (!List(path, entries, error)) return false;
    for (const Entry& e : entries) {
        if (aborted_) return Fail("Stopped", error);
        const std::string child = Join(path, e.name);
        if (e.folder && !e.link ? !RemoveTree(child, error) : !RemoveFile(child, error)) return false;
    }
    return RemoveFolder(path, error);
}

bool Client::Rename(const std::string& from, const std::string& to, std::string& error) {
    if (!SafeArgument(from) || !SafeArgument(to)) return Fail("That name can't be sent", error);
    return Expect("RNFR " + from, 3, error) && Expect("RNTO " + to, 2, error);
}

bool Client::Download(const std::string& remote, const std::filesystem::path& local, uint64_t size,
                      const Progress& progress, std::string& error) {
    if (!SafeArgument(remote)) return Fail("That name can't be sent", error);
    std::filesystem::path partial = local;
    partial += L".part";
    std::ofstream file(partial, std::ios::binary | std::ios::trunc);
    if (!file) return Fail("Couldn't write " + WideToUtf8(local.wstring()), error);
    std::unique_ptr<Channel> data;
    if (!StartTransfer("RETR " + remote, data, error)) {
        file.close();
        std::error_code ec;
        std::filesystem::remove(partial, ec);
        return false;
    }
    std::string buf(kChunk, '\0');
    uint64_t done = 0;
    bool ok = true, cancelled = false;
    for (;;) {
        const int n = data->Receive(buf.data(), buf.size());
        if (n < 0) {
            ok = false;
            cancelled = true;
            error = aborted_ ? "Stopped" : "The download was cut off";
            break;
        }
        if (n == 0) break;
        file.write(buf.data(), n);
        if (!file) {
            ok = false;
            cancelled = true;
            error = "Couldn't write " + WideToUtf8(local.wstring()) + " (is the disk full?)";
            break;
        }
        done += static_cast<uint64_t>(n);
        if (progress && !progress(done, size)) {
            ok = false;
            cancelled = true;
            error = "Cancelled";
            break;
        }
    }
    file.close();
    std::string finishError;
    if (!FinishTransfer(data, cancelled, finishError) && ok) {
        ok = false;
        error = finishError;
    }
    std::error_code ec;
    if (ok) {
        std::filesystem::rename(partial, local, ec);
        if (ec) {
            std::filesystem::remove(partial, ec);
            return Fail("Couldn't replace " + WideToUtf8(local.wstring()), error);
        }
        return true;
    }
    std::filesystem::remove(partial, ec);
    return false;
}

bool Client::Upload(const std::filesystem::path& local, const std::string& remote, const Progress& progress,
                    std::string& error) {
    if (!SafeArgument(remote)) return Fail("That name can't be sent", error);
    std::ifstream file(local, std::ios::binary);
    if (!file) return Fail("Couldn't read " + WideToUtf8(local.wstring()), error);
    std::error_code ec;
    const uint64_t total = std::filesystem::file_size(local, ec);
    std::unique_ptr<Channel> data;
    if (!StartTransfer("STOR " + remote, data, error)) return false;
    std::string buf(kChunk, '\0');
    uint64_t done = 0;
    bool cancelled = false;
    while (file) {
        file.read(buf.data(), static_cast<std::streamsize>(buf.size()));
        const std::streamsize n = file.gcount();
        if (n <= 0) break;
        if (!data->Send(buf.data(), static_cast<size_t>(n))) {
            cancelled = true;
            error = aborted_ ? "Stopped" : "The upload was cut off";
            break;
        }
        done += static_cast<uint64_t>(n);
        if (progress && !progress(done, total)) {
            cancelled = true;
            error = "Cancelled";
            break;
        }
    }
    std::string finishError;
    const bool finished = FinishTransfer(data, cancelled, finishError);
    if (cancelled) {
        // Not left half there.
        if (control_ && !aborted_) RemoveFile(remote, finishError);
        return false;
    }
    if (!finished) error = finishError;
    return finished;
}

bool Client::DownloadFolder(const std::string& remote, const std::filesystem::path& local, const Progress& progress,
                            TreeCount& count, std::string& error) {
    // Looked through first, for the total.
    struct Item {
        std::string remote;
        std::filesystem::path local;
        bool folder;
        uint64_t size;
    };
    std::vector<Item> items{{remote, local, true, 0}};
    uint64_t total = 0;
    for (size_t i = 0; i < items.size(); ++i) {
        if (!items[i].folder) continue;
        if (TooDeep(items[i].remote) || items.size() > 1000000) return Fail("The folder holds too much, or folders nested too deeply", error);
        std::vector<Entry> entries;
        if (!List(items[i].remote, entries, error)) return false;
        for (const Entry& e : entries) {
            if (e.link) {
                ++count.skipped;
                continue;
            }
            const std::filesystem::path to = items[i].local / Utf8ToWide(WindowsFileName(e.name));
            items.push_back({Join(items[i].remote, e.name), to, e.folder, e.size});
            if (!e.folder) total += e.size;
        }
    }
    uint64_t before = 0;
    for (const Item& item : items) {
        if (aborted_) return Fail("Stopped", error);
        std::error_code ec;
        if (item.folder) {
            std::filesystem::create_directories(item.local, ec);
            if (ec) return Fail("Couldn't make " + WideToUtf8(item.local.wstring()), error);
            ++count.folders;
            continue;
        }
        const uint64_t base = before;
        if (!Download(item.remote, item.local, item.size,
                      [&](uint64_t done, uint64_t) { return !progress || progress(base + done, total); }, error))
            return false;
        before += item.size;
        ++count.files;
    }
    return true;
}

bool Client::UploadFolder(const std::filesystem::path& local, const std::string& remote, const Progress& progress,
                          TreeCount& count, std::string& error) {
    struct Item {
        std::filesystem::path local;
        std::string remote;
        bool folder;
        uint64_t size;
    };
    std::vector<Item> items{{local, remote, true, 0}};
    uint64_t total = 0;
    for (size_t i = 0; i < items.size(); ++i) {
        if (!items[i].folder) continue;
        std::error_code ec;
        for (const auto& entry : std::filesystem::directory_iterator(items[i].local, ec)) {
            std::error_code ec2;
            const auto status = entry.symlink_status(ec2);
            const std::string name = WideToUtf8(entry.path().filename().wstring());
            if (std::filesystem::is_symlink(status) || !SafeArgument(name)) {
                ++count.skipped;
                continue;
            }
            const bool folder = std::filesystem::is_directory(status);
            if (!folder && !std::filesystem::is_regular_file(status)) {
                ++count.skipped;
                continue;
            }
            const uint64_t size = folder ? 0 : entry.file_size(ec2);
            items.push_back({entry.path(), Join(items[i].remote, name), folder, size});
            total += size;
        }
        if (ec) return Fail("Couldn't read " + WideToUtf8(items[i].local.wstring()), error);
    }
    uint64_t before = 0;
    for (const Item& item : items) {
        if (aborted_) return Fail("Stopped", error);
        if (item.folder) {
            Reply r;
            // A folder already there is used as it is.
            if (!Command("MKD " + item.remote, r, error)) return false;
            ++count.folders;
            continue;
        }
        const uint64_t base = before;
        if (!Upload(item.local, item.remote,
                    [&](uint64_t done, uint64_t) { return !progress || progress(base + done, total); }, error))
            return false;
        before += item.size;
        ++count.files;
    }
    return true;
}

}  // namespace tn::ftp
