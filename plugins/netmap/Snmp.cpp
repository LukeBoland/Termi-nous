#include "Snmp.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <sstream>

#include "SecretVault.h"

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "bcrypt.lib")

namespace tn::netmap {

namespace {

constexpr size_t kMostValues = 20000;  // of one part of the tree
constexpr int kTries = 3;
constexpr DWORD kWaitMs[kTries] = {1500, 2500, 4000};
// Values asked for at once. Some devices don't answer a question for many, so it is asked again for fewer.
constexpr int kAtATime[kTries] = {25, 5, 1};
constexpr size_t kMostNeighbours = 1000;

// --- BER

// One value taken off the front of `in`: its tag and contents. False if it is cut short.
bool Take(std::string_view& in, uint8_t& tag, std::string_view& contents) {
    if (in.size() < 2) return false;
    tag = static_cast<uint8_t>(in[0]);
    size_t size = static_cast<uint8_t>(in[1]), at = 2;
    if (size & 0x80) {
        const size_t digits = size & 0x7F;
        if (digits == 0 || digits > 4 || in.size() < 2 + digits) return false;
        size = 0;
        for (size_t i = 0; i < digits; ++i) size = size << 8 | static_cast<uint8_t>(in[at++]);
    }
    if (size > in.size() - at) return false;
    contents = in.substr(at, size);
    in.remove_prefix(at + size);
    return true;
}

bool Expect(std::string_view& in, uint8_t wanted, std::string_view& contents) {
    uint8_t tag = 0;
    return Take(in, tag, contents) && tag == wanted;
}

bool Number(std::string_view contents, bool isSigned, int64_t& out) {
    if (contents.empty() || contents.size() > 9) return false;
    uint64_t n = isSigned && (contents[0] & 0x80) ? ~0ull : 0;
    for (const char c : contents) n = n << 8 | static_cast<uint8_t>(c);
    out = static_cast<int64_t>(n);
    return true;
}

bool TakeInt(std::string_view& in, int32_t& out) {
    std::string_view contents;
    int64_t n = 0;
    if (!Expect(in, 2, contents) || !Number(contents, true, n) || n < INT32_MIN || n > INT32_MAX) return false;
    out = static_cast<int32_t>(n);
    return true;
}

bool ReadOid(std::string_view contents, Oid& out) {
    out.clear();
    if (contents.empty() || contents.size() > 512) return false;
    uint64_t n = 0;
    bool open = false;
    for (const char ch : contents) {
        const uint8_t c = static_cast<uint8_t>(ch);
        n = n << 7 | (c & 0x7F);
        if (n > 0xFFFFFFFFull) return false;
        open = (c & 0x80) != 0;
        if (open) continue;
        if (out.empty()) {
            const uint32_t first = n < 40 ? 0 : n < 80 ? 1 : 2;
            out.push_back(first);
            out.push_back(static_cast<uint32_t>(n - first * 40));
        } else {
            out.push_back(static_cast<uint32_t>(n));
        }
        n = 0;
    }
    return !open;
}

std::string Tlv(uint8_t tag, const std::string& contents) {
    std::string out(1, static_cast<char>(tag));
    if (contents.size() < 0x80) {
        out.push_back(static_cast<char>(contents.size()));
    } else {
        std::string size;
        for (size_t n = contents.size(); n; n >>= 8) size.insert(size.begin(), static_cast<char>(n & 0xFF));
        out.push_back(static_cast<char>(0x80 | size.size()));
        out += size;
    }
    return out + contents;
}

std::string Integer(int64_t n, uint8_t tag = 2) {
    std::string bytes;
    for (int i = 7; i >= 0; --i) bytes.push_back(static_cast<char>(static_cast<uint64_t>(n) >> (i * 8)));
    while (bytes.size() > 1 && ((bytes[0] == '\0' && !(bytes[1] & 0x80)) || (bytes[0] == '\xFF' && (bytes[1] & 0x80))))
        bytes.erase(bytes.begin());
    return Tlv(tag, bytes);
}

std::string OidBytes(const Oid& oid) {
    std::string out;
    const auto put = [&](uint32_t n) {
        char part[5];
        int count = 0;
        do part[count++] = static_cast<char>(n & 0x7F);
        while (n >>= 7);
        while (count > 1) out.push_back(static_cast<char>(part[--count] | 0x80));
        out.push_back(part[0]);
    };
    if (oid.size() < 2) return std::string(1, '\0');
    put(oid[0] * 40 + oid[1]);
    for (size_t i = 2; i < oid.size(); ++i) put(oid[i]);
    return out;
}

std::string EncodePdu(const Pdu& pdu) {
    std::string values;
    for (const VarBind& v : pdu.values) {
        std::string value;
        switch (v.type) {
            case 2: case 0x41: case 0x42: case 0x43: case 0x46: value = Integer(v.number, v.type); break;
            case 4: case 0x40: value = Tlv(v.type, v.bytes); break;
            default: value = Tlv(v.type, "");
        }
        values += Tlv(0x30, Tlv(6, OidBytes(v.oid)) + value);
    }
    return Tlv(pdu.type, Integer(pdu.id) + Integer(pdu.status) + Integer(pdu.index) + Tlv(0x30, values));
}

bool TakePdu(std::string_view& in, Pdu& pdu) {
    pdu = {};
    std::string_view body, list;
    if (!Take(in, pdu.type, body) || (pdu.type & 0xE0) != 0xA0) return false;
    if (!TakeInt(body, pdu.id) || !TakeInt(body, pdu.status) || !TakeInt(body, pdu.index) || !Expect(body, 0x30, list)) return false;
    while (!list.empty()) {
        std::string_view item, contents;
        VarBind v;
        if (!Expect(list, 0x30, item) || !Expect(item, 6, contents) || !ReadOid(contents, v.oid) || !Take(item, v.type, contents))
            return false;
        // A value that can't be read is left out, not the whole answer: some devices send an empty number or OID.
        switch (v.type) {
            case 2:
                if (!Number(contents, true, v.number)) v.type = 5;
                break;
            case 0x41: case 0x42: case 0x43: case 0x46:
                if (!Number(contents, false, v.number)) v.type = 5;
                break;
            case 6: {
                Oid oid;
                if (ReadOid(contents, oid)) v.bytes = OidText(oid);
                else v.type = 5;
                break;
            }
            default: v.bytes = std::string(contents);
        }
        pdu.values.push_back(std::move(v));
    }
    return true;
}

// --- Version 3's sign-in and encryption (RFC 3414, 3826 and 7860)

LPCWSTR Algorithm(Auth auth) {
    switch (auth) {
        case Auth::Md5: return BCRYPT_MD5_ALGORITHM;
        case Auth::Sha1: return BCRYPT_SHA1_ALGORITHM;
        case Auth::Sha256: return BCRYPT_SHA256_ALGORITHM;
        case Auth::Sha512: return BCRYPT_SHA512_ALGORITHM;
        default: return nullptr;
    }
}

size_t SignatureSize(Auth auth) {
    switch (auth) {
        case Auth::Md5: case Auth::Sha1: return 12;
        case Auth::Sha256: return 24;
        case Auth::Sha512: return 48;
        default: return 0;
    }
}

// A hash of what `feed` gives it, or an HMAC with `key`.
std::string Hash(Auth auth, const std::string* key, const std::function<void(const std::function<void(std::string_view)>&)>& feed) {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    std::string out;
    DWORD size = 0, got = 0;
    const LPCWSTR name = Algorithm(auth);
    if (!name || BCryptOpenAlgorithmProvider(&algorithm, name, nullptr, key ? BCRYPT_ALG_HANDLE_HMAC_FLAG : 0) < 0) return out;
    if (BCryptGetProperty(algorithm, BCRYPT_HASH_LENGTH, reinterpret_cast<PUCHAR>(&size), sizeof(size), &got, 0) >= 0 &&
        BCryptCreateHash(algorithm, &hash, nullptr, 0, key ? reinterpret_cast<PUCHAR>(const_cast<char*>(key->data())) : nullptr,
                         key ? static_cast<ULONG>(key->size()) : 0, 0) >= 0) {
        bool ok = true;
        feed([&](std::string_view part) {
            ok = ok && BCryptHashData(hash, reinterpret_cast<PUCHAR>(const_cast<char*>(part.data())), static_cast<ULONG>(part.size()), 0) >= 0;
        });
        out.resize(size);
        if (!ok || BCryptFinishHash(hash, reinterpret_cast<PUCHAR>(out.data()), size, 0) < 0) out.clear();
        BCryptDestroyHash(hash);
    }
    BCryptCloseAlgorithmProvider(algorithm, 0);
    return out;
}

std::string Signature(Auth auth, const std::string& key, std::string_view message) {
    std::string out = Hash(auth, &key, [&](const auto& add) { add(message); });
    out.resize(std::min(out.size(), SignatureSize(auth)));
    return out;
}

// Encrypts or decrypts. DES's text is a multiple of 8 bytes; AES's may be of any size.
bool Cipher(Privacy privacy, bool encrypt, const std::string& key, std::string iv, std::string text, std::string& out) {
    const bool des = privacy == Privacy::Des;
    const size_t size = text.size(), block = des ? 8 : 16;
    out.clear();
    if (key.size() < 16 || iv.size() != block || size == 0) return false;
    if (des && !encrypt && size % 8) return false;
    text.resize((size + block - 1) / block * block);  // for AES the rest is cut off again: each byte depends on those before
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_KEY_HANDLE handle = nullptr;
    if (BCryptOpenAlgorithmProvider(&algorithm, des ? BCRYPT_DES_ALGORITHM : BCRYPT_AES_ALGORITHM, nullptr, 0) < 0) return false;
    const LPCWSTR mode = des ? BCRYPT_CHAIN_MODE_CBC : BCRYPT_CHAIN_MODE_CFB;
    DWORD feedback = 16, got = 0;
    bool ok = BCryptSetProperty(algorithm, BCRYPT_CHAINING_MODE, reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(mode)),
                                static_cast<ULONG>((wcslen(mode) + 1) * sizeof(wchar_t)), 0) >= 0 &&
              BCryptGenerateSymmetricKey(algorithm, &handle, nullptr, 0, reinterpret_cast<PUCHAR>(const_cast<char*>(key.data())),
                                         des ? 8 : 16, 0) >= 0 &&
              (des || BCryptSetProperty(handle, BCRYPT_MESSAGE_BLOCK_LENGTH, reinterpret_cast<PUCHAR>(&feedback), sizeof(feedback), 0) >= 0);
    if (ok) {
        out.resize(text.size());
        const auto run = encrypt ? BCryptEncrypt : BCryptDecrypt;
        ok = run(handle, reinterpret_cast<PUCHAR>(text.data()), static_cast<ULONG>(text.size()), nullptr, reinterpret_cast<PUCHAR>(iv.data()),
                 static_cast<ULONG>(iv.size()), reinterpret_cast<PUCHAR>(out.data()), static_cast<ULONG>(out.size()), &got, 0) >= 0 &&
             got == out.size();
        if (ok && !des) out.resize(size);
    }
    if (handle) BCryptDestroyKey(handle);
    BCryptCloseAlgorithmProvider(algorithm, 0);
    if (!ok) out.clear();
    return ok;
}

std::string BigEndian(uint64_t n, int bytes) {
    std::string out;
    for (int i = bytes - 1; i >= 0; --i) out.push_back(static_cast<char>(n >> (i * 8)));
    return out;
}

std::string StartVector(Privacy privacy, const Engine& engine, const std::string& salt) {
    if (privacy == Privacy::Aes)
        return BigEndian(static_cast<uint32_t>(engine.boots), 4) + BigEndian(static_cast<uint32_t>(engine.time), 4) + salt;
    std::string iv = engine.privacyKey.substr(8, 8);
    for (size_t i = 0; i < iv.size(); ++i) iv[i] = static_cast<char>(iv[i] ^ salt[i]);
    return iv;
}

bool SameBytes(const std::string& a, const std::string& b) {  // in a time that doesn't tell how much was right
    if (a.size() != b.size() || a.empty()) return false;
    unsigned char differ = 0;
    for (size_t i = 0; i < a.size(); ++i) differ = static_cast<unsigned char>(differ | (a[i] ^ b[i]));
    return differ == 0;
}

}  // namespace

std::string OidText(const Oid& oid) {
    std::string out;
    for (const uint32_t n : oid) out += (out.empty() ? "" : ".") + std::to_string(n);
    return out;
}

void SnmpLogin::Wipe() {
    WipeString(community);
    WipeString(authPassword);
    WipeString(privacyPassword);
}

// --- Settings

namespace {

struct Named {
    int value;
    const char* id;
};
constexpr Named kAuths[] = {{0, "none"}, {1, "md5"}, {2, "sha1"}, {3, "sha256"}, {4, "sha512"}};
constexpr Named kPrivacies[] = {{0, "none"}, {1, "des"}, {2, "aes"}};

template <size_t N>
int ValueOf(const Named (&names)[N], const std::string& id) {
    for (const Named& n : names)
        if (id == n.id) return n.value;
    return -1;
}

}  // namespace

std::string SnmpSettingsError(const SnmpSettings& s) {
    if (s.version != 2 && s.version != 3) return "SNMP's version has to be 2 (2c) or 3.";
    if (s.port < 1 || s.port > 65535) return "SNMP's port has to be a number from 1 to 65535 (usually 161).";
    if (s.version == 2) return ValidateCredentialRef(s.communityFrom);
    if (s.user.empty() || s.user.size() > 32) return "Type the SNMP version 3 user name (32 characters at most).";
    if (s.auth == Auth::None)
        return s.privacy == Privacy::None ? std::string() : "SNMP's privacy needs an authentication kind as well.";
    if (s.authFrom.empty()) return "Choose the saved password that holds SNMP's authentication password.";
    if (const std::string why = ValidateCredentialRef(s.authFrom); !why.empty()) return why;
    if (s.privacy == Privacy::None) return {};
    if (s.privacyFrom.empty()) return "Choose the saved password that holds SNMP's privacy password.";
    return ValidateCredentialRef(s.privacyFrom);
}

SnmpSettings SnmpSettingsFromJson(const Json& saved, std::vector<std::string>* warnings) {
    SnmpSettings s;
    if (!saved.isObject()) return s;
    s.version = saved["version"].asInt(2);
    s.port = saved["port"].asInt(161);
    s.communityFrom = saved["communityFrom"].asString();
    s.user = saved["user"].asString();
    s.authFrom = saved["authFrom"].asString();
    s.privacyFrom = saved["privacyFrom"].asString();
    const int auth = ValueOf(kAuths, saved["auth"].asString("none")), privacy = ValueOf(kPrivacies, saved["privacy"].asString("none"));
    std::string why = auth < 0 ? "\"auth\" has to be none, md5, sha1, sha256 or sha512." : privacy < 0 ? "\"privacy\" has to be none, des or aes." : "";
    if (why.empty()) {
        s.auth = static_cast<Auth>(auth);
        s.privacy = static_cast<Privacy>(privacy);
        why = SnmpSettingsError(s);
    }
    if (why.empty()) return s;
    if (warnings) warnings->push_back("networkMap: the SNMP sign-in isn't used. " + why);
    return {};
}

Json SnmpSettingsToJson(const SnmpSettings& s) {
    if (s == SnmpSettings{}) return {};
    Json j = Json::MakeObject();
    j.set("version", s.version);
    if (s.port != 161) j.set("port", s.port);
    if (s.version == 2) {
        j.set("communityFrom", s.communityFrom);
        return j;
    }
    j.set("user", s.user);
    j.set("auth", kAuths[static_cast<int>(s.auth)].id);
    if (s.auth != Auth::None) j.set("authFrom", s.authFrom);
    j.set("privacy", kPrivacies[static_cast<int>(s.privacy)].id);
    if (s.privacy != Privacy::None) j.set("privacyFrom", s.privacyFrom);
    return j;
}

std::string PasswordToKey(Auth auth, const std::string& password, const std::string& engineId) {
    if (password.size() < 8 || auth == Auth::None) return {};
    std::string key = Hash(auth, nullptr, [&](const auto& add) {
        // The password over and over, to a megabyte: in pieces that end where the password does.
        constexpr size_t kAll = 1048576;
        std::string piece;
        while (piece.size() < 4096) piece += password;
        for (size_t done = 0; done < kAll; done += piece.size())
            add(std::string_view(piece).substr(0, std::min(piece.size(), kAll - done)));
        WipeString(piece);
    });
    std::string local = Hash(auth, nullptr, [&](const auto& add) {
        add(key);
        add(engineId);
        add(key);
    });
    WipeString(key);
    return local;
}

bool MakeKeys(const SnmpLogin& login, Engine& engine, std::string& error) {
    engine.authKey.clear();
    engine.privacyKey.clear();
    if (login.auth == Auth::None) return true;
    engine.authKey = PasswordToKey(login.auth, login.authPassword, engine.id);
    if (engine.authKey.empty()) {
        error = "SNMP's authentication password has to have 8 characters or more.";
        return false;
    }
    if (login.privacy == Privacy::None) return true;
    engine.privacyKey = PasswordToKey(login.auth, login.privacyPassword, engine.id);
    if (engine.privacyKey.size() < 16) {
        error = "SNMP's privacy password has to have 8 characters or more.";
        return false;
    }
    return true;
}

std::string EncodeV2(const std::string& community, const Pdu& pdu) {
    return Tlv(0x30, Integer(1) + Tlv(4, community) + EncodePdu(pdu));
}

bool DecodeV2(std::string_view message, const std::string& community, Pdu& pdu) {
    std::string_view body, name;
    int32_t version = 0;
    return Expect(message, 0x30, body) && TakeInt(body, version) && version == 1 && Expect(body, 4, name) && name == community &&
           TakePdu(body, pdu);
}

std::string EncodeV3(const SnmpLogin& login, const Engine& engine, int32_t messageId, const Pdu& pdu, uint64_t salt) {
    const bool sign = !engine.authKey.empty(), encrypt = sign && !engine.privacyKey.empty();
    std::string data = Tlv(0x30, Tlv(4, engine.id) + Tlv(4, "") + EncodePdu(pdu)), saltBytes;
    if (encrypt) {
        saltBytes = login.privacy == Privacy::Des ? BigEndian(static_cast<uint32_t>(engine.boots), 4) + BigEndian(salt & 0xFFFFFFFF, 4)
                                                  : BigEndian(salt, 8);
        std::string hidden;
        if (!Cipher(login.privacy, true, engine.privacyKey, StartVector(login.privacy, engine, saltBytes), data, hidden)) return {};
        data = Tlv(4, hidden);
    }
    const std::string blank(sign ? SignatureSize(login.auth) : 0, '\0');
    const char flags = static_cast<char>(4 | (encrypt ? 2 : 0) | (sign ? 1 : 0));  // 4: say it if that isn't right
    const std::string head = Integer(3) + Tlv(0x30, Integer(messageId) + Integer(65507) + Tlv(4, std::string(1, flags)) + Integer(3));
    const auto whole = [&](const std::string& signature) {
        return Tlv(0x30, head + Tlv(4, Tlv(0x30, Tlv(4, engine.id) + Integer(engine.boots) + Integer(engine.time) +
                                                     Tlv(4, engine.id.empty() ? "" : login.user) + Tlv(4, signature) + Tlv(4, saltBytes))) +
                             data);
    };
    const std::string message = whole(blank);
    return sign ? whole(Signature(login.auth, engine.authKey, message)) : message;
}

V3 DecodeV3(std::string_view message, const SnmpLogin& login, const Engine& engine, Pdu& pdu, int32_t& messageId, Engine& from,
            bool& signedMessage) {
    signedMessage = false;
    const std::string_view all = message;
    std::string_view body, head, flags, security, inner, id, user, signature, salt, data;
    int32_t version = 0, most = 0, model = 0;
    if (!Expect(message, 0x30, body) || !TakeInt(body, version) || version != 3 || !Expect(body, 0x30, head) ||
        !TakeInt(head, messageId) || !TakeInt(head, most) || !Expect(head, 4, flags) || flags.size() != 1 || !TakeInt(head, model) ||
        model != 3 || !Expect(body, 4, security) || !Expect(security, 0x30, inner) || !Expect(inner, 4, id) || !TakeInt(inner, from.boots) ||
        !TakeInt(inner, from.time) || !Expect(inner, 4, user) || !Expect(inner, 4, signature) || !Expect(inner, 4, salt))
        return V3::Bad;
    from.id = std::string(id);
    const bool isSigned = (flags[0] & 1) != 0, hidden = (flags[0] & 2) != 0;
    if (isSigned) {
        if (engine.authKey.empty() || from.id != engine.id || signature.size() != SignatureSize(login.auth) || user != login.user)
            return V3::NotAuthentic;
        std::string copy(all);
        std::fill_n(copy.begin() + (signature.data() - all.data()), signature.size(), '\0');
        if (!SameBytes(Signature(login.auth, engine.authKey, copy), std::string(signature))) return V3::NotAuthentic;
        signedMessage = true;
    }
    std::string clear;
    if (hidden) {
        std::string_view contents;
        Engine sender = from;
        sender.privacyKey = engine.privacyKey;
        if (!isSigned || engine.privacyKey.empty() || salt.size() != 8 || !Expect(body, 4, contents) ||
            !Cipher(login.privacy, false, engine.privacyKey, StartVector(login.privacy, sender, std::string(salt)),
                    std::string(contents), clear))
            return V3::Bad;
        body = clear;
    }
    std::string_view context;
    if (!Expect(body, 0x30, data) || !Expect(data, 4, context) || !Expect(data, 4, context) || !TakePdu(data, pdu)) return V3::Bad;
    // An answer has to be protected as the question was: only a report of what was wrong with it needn't be.
    if (pdu.type != 0xA8 && (isSigned != !engine.authKey.empty() || hidden != !engine.privacyKey.empty())) return V3::NotAuthentic;
    return V3::Ok;
}

// --- What the answers mean

namespace {

const Oid kSystem = {1, 3, 6, 1, 2, 1, 1};
const Oid kInterfaceMac = {1, 3, 6, 1, 2, 1, 2, 2, 1, 6};
const Oid kInterfaceName = {1, 3, 6, 1, 2, 1, 31, 1, 1, 1, 1};
const Oid kInterfaceType = {1, 3, 6, 1, 2, 1, 2, 2, 1, 3};
const Oid kInterfaceSpeed = {1, 3, 6, 1, 2, 1, 2, 2, 1, 5};             // bits a second, at most 4294967295
const Oid kInterfaceHighSpeed = {1, 3, 6, 1, 2, 1, 31, 1, 1, 1, 15};    // Mbps
const Oid kMau = {1, 3, 6, 1, 2, 1, 26, 2, 1, 1, 3};                    // by interface: 1.3.6.1.2.1.26.4 and the type
const Oid kLldpMau = {1, 0, 8802, 1, 1, 2, 1, 5, 4623, 1, 2, 1, 1, 4};  // by LLDP's port: the type
const Oid kArp = {1, 3, 6, 1, 2, 1, 4, 22, 1, 2};
const Oid kBridgePort = {1, 3, 6, 1, 2, 1, 17, 1, 4, 1, 2};
const Oid kBridgeTable = {1, 3, 6, 1, 2, 1, 17, 4, 3, 1, 2};
const Oid kVlanTable = {1, 3, 6, 1, 2, 1, 17, 7, 1, 2, 2, 1, 2};
// Q-BRIDGE-MIB (RFC 4363). By bridge port, the VLAN of what comes in without a tag; and by VLAN, the ports that send it on,
// and those of them that do so without a tag: a bit each, the first port's the highest. As it is, and as it is set up.
const Oid kPortVlan = {1, 3, 6, 1, 2, 1, 17, 7, 1, 4, 5, 1, 1};
const Oid kVlanPorts = {1, 3, 6, 1, 2, 1, 17, 7, 1, 4, 2, 1, 4};
const Oid kVlanUntagged = {1, 3, 6, 1, 2, 1, 17, 7, 1, 4, 2, 1, 5};
const Oid kSetVlanPorts = {1, 3, 6, 1, 2, 1, 17, 7, 1, 4, 3, 1, 2};
const Oid kSetVlanUntagged = {1, 3, 6, 1, 2, 1, 17, 7, 1, 4, 3, 1, 4};
// TP-Link's own (TPLINK-DOT1Q-VLAN-MIB). By interface, what the port is called in the lists and the VLAN of what comes in
// without a tag; and by VLAN, the ports that send it on with a tag, and without: "1/0/5-6,1/0/25,LAG1".
const Oid kTpLink = {1, 3, 6, 1, 4, 1, 11863};
const Oid kTpPortName = {1, 3, 6, 1, 4, 1, 11863, 6, 14, 1, 1, 1, 1, 1};
const Oid kTpPortVlan = {1, 3, 6, 1, 4, 1, 11863, 6, 14, 1, 1, 1, 1, 3};
const Oid kTpTagged = {1, 3, 6, 1, 4, 1, 11863, 6, 14, 1, 2, 1, 1, 3};
const Oid kTpUntagged = {1, 3, 6, 1, 4, 1, 11863, 6, 14, 1, 2, 1, 1, 4};
const Oid kLldpLocal = {1, 0, 8802, 1, 1, 2, 1, 3};
const Oid kLldpRemote = {1, 0, 8802, 1, 1, 2, 1, 4, 1, 1};
const Oid kLldpAddress = {1, 0, 8802, 1, 1, 2, 1, 4, 2, 1};
const Oid kCdp = {1, 3, 6, 1, 4, 1, 9, 9, 23, 1, 2, 1, 1};

// What follows `root` in `oid`; false if it isn't under it.
bool Under(const Oid& oid, const Oid& root, Oid* rest = nullptr) {
    if (oid.size() < root.size() || !std::equal(root.begin(), root.end(), oid.begin())) return false;
    if (rest) rest->assign(oid.begin() + static_cast<ptrdiff_t>(root.size()), oid.end());
    return true;
}

// The number of a type of Ethernet from the OID that stands for it.
int64_t MauNumber(const std::string& oid) {
    static const std::string root = "1.3.6.1.2.1.26.4.";
    if (oid.rfind(root, 0) != 0 || oid.size() > root.size() + 4) return 0;
    return std::atoi(oid.c_str() + root.size());
}

// Numbers of an OID as the bytes they stand for; empty if they aren't bytes.
std::string Bytes(const Oid& oid, size_t from, size_t count) {
    std::string out;
    if (oid.size() < from + count) return out;
    for (size_t i = from; i < from + count; ++i) {
        if (oid[i] > 255) return {};
        out.push_back(static_cast<char>(oid[i]));
    }
    return out;
}

std::string AddressFromBytes(const std::string& b) {
    if (b.size() != 4 || b == std::string(4, '\0')) return {};
    std::string out;
    for (const char c : b) out += (out.empty() ? "" : ".") + std::to_string(static_cast<unsigned char>(c));
    return out;
}

std::string Lower(std::string s) {
    for (char& c : s) c = c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
    return s;
}

// The ports of a list like "1/0/5-6, LAG1" or "1/0/5-1/0/6".
std::set<std::string> PortList(const std::string& text) {
    std::set<std::string> out;
    std::stringstream parts(Lower(text));
    for (std::string part; std::getline(parts, part, ',') && out.size() < 1024;) {
        std::erase_if(part, [](unsigned char c) { return c <= ' '; });
        const size_t dash = part.find('-');
        const std::string first = part.substr(0, dash);
        const size_t digits = first.find_last_not_of("0123456789") + 1;  // 0 if it is a number alone
        if (dash == std::string::npos || digits >= first.size() || first.size() - digits > 5) {
            if (!first.empty()) out.insert(first);
            continue;
        }
        const std::string last = part.substr(part.find_last_not_of("0123456789") + 1);
        const int from = std::atoi(first.c_str() + digits), to = last.empty() || last.size() > 5 ? from : std::atoi(last.c_str());
        for (int n = from; n <= std::min(to, from + 1023); ++n) out.insert(first.substr(0, digits) + std::to_string(n));
        out.insert(first);
    }
    return out;
}

Kind KindFromCapabilities(const std::string& bits) {
    const unsigned char b = bits.empty() ? 0 : static_cast<unsigned char>(bits[0]);
    if (b & 0x10) return Kind::AccessPoint;
    if (b & 0x04) return Kind::Phone;
    if (b & 0x20) return Kind::Switch;  // also when it routes as well, as a layer 3 switch does
    if (b & 0x08) return Kind::Router;
    if (b & 0x01) return Kind::Computer;
    return Kind::Unknown;
}

}  // namespace

const std::vector<Oid>& FactRoots() {
    static const std::vector<Oid> roots = {kSystem,      kInterfaceName, kInterfaceMac, kArp,         kBridgePort, kBridgeTable,
                                           kVlanTable,   kLldpLocal,     kLldpRemote,   kLldpAddress, kCdp,
                                           kInterfaceType, kInterfaceSpeed, kInterfaceHighSpeed, kMau, kLldpMau,
                                           kPortVlan,    kVlanPorts,     kVlanUntagged, kSetVlanPorts, kSetVlanUntagged};
    return roots;
}

const std::vector<Oid>& VendorRoots(const std::vector<VarBind>& system) {
    static const std::vector<Oid> none, tpLink = {kTpPortName, kTpPortVlan, kTpTagged, kTpUntagged};
    Oid at;
    for (const VarBind& v : system)
        if (Under(v.oid, kSystem, &at) && !at.empty() && at[0] == 2) return (v.bytes + ".").rfind(OidText(kTpLink) + ".", 0) == 0 ? tpLink : none;
    return none;
}

Medium MediumOfMau(int64_t type) {
    const auto in = [&](std::initializer_list<std::pair<int, int>> ranges) {
        return std::any_of(ranges.begin(), ranges.end(), [&](const auto& r) { return type >= r.first && type <= r.second; });
    };
    // BASE-T and its kin, coaxial and twinaxial cable. Not the KR and KX types, which are inside a device.
    if (in({{1, 2}, {4, 5}, {9, 11}, {14, 16}, {19, 20}, {27, 30}, {41, 43}, {54, 54}, {71, 71}, {75, 75}, {79, 79}, {88, 89}, {94, 94},
            {97, 98}, {103, 105}, {113, 113}, {117, 117}, {123, 123}, {131, 131}, {141, 144}, {151, 153}, {218, 218}, {220, 220},
            {237, 237}, {239, 239}, {241, 241}, {243, 243}, {250, 250}}))
        return Medium::Copper;
    // SX, LX, SR, LR, ER, BX, PON and the like. Not the R, W and X types, which can be either.
    if (in({{3, 3}, {6, 8}, {12, 13}, {17, 18}, {23, 26}, {32, 32}, {34, 36}, {38, 40}, {44, 53}, {55, 55}, {59, 69}, {72, 74}, {76, 78},
            {80, 87}, {93, 93}, {95, 95}, {102, 102}, {106, 108}, {114, 115}, {119, 122}, {125, 126}, {128, 130}, {133, 134}, {136, 140},
            {145, 150}, {154, 217}, {219, 219}, {221, 222}, {225, 236}, {244, 249}}))
        return Medium::Fibre;
    return Medium::Unknown;
}

Facts ReadFacts(const std::vector<VarBind>& values) {
    Facts facts;
    int64_t services = 0;
    std::map<uint32_t, std::string> interfaceName, lldpPortId, lldpPortText;
    std::map<uint32_t, uint32_t> bridgePort;                    // to its interface
    std::map<uint32_t, std::set<std::string>> learned;          // by bridge port
    std::map<std::string, uint32_t> seenAt;                     // MAC addresses, to their bridge port
    std::set<std::string> own;
    std::map<std::pair<uint32_t, uint32_t>, Neighbour> lldp, cdp;  // by local port or interface, and a number
    std::string interfaceMac;
    struct Interface {
        Medium medium = Medium::Unknown;
        int speed = 0;
        int vlan = 0;
    };
    std::map<uint32_t, int> portVlan;                                          // by bridge port
    std::map<std::pair<bool, uint32_t>, std::pair<std::string, std::string>> vlanPorts;  // as set up or not, by VLAN: all, and without a tag
    std::map<uint32_t, std::string> tpName;  // TP-Link's, by interface
    std::map<uint32_t, int> tpVlan;
    std::map<uint32_t, std::set<std::string>> tpTagged, tpUntagged;  // by VLAN
    std::map<uint32_t, Interface> interfaces;
    std::map<uint32_t, Medium> lldpMedium;
    std::map<std::pair<uint32_t, uint32_t>, int64_t> farPortKind;  // LLDP: 5 a name, 7 the device's own number
    for (const VarBind& v : values) {
        Oid at;
        if (v.type >= 0x80) continue;  // nothing there
        if (Under(v.oid, kSystem, &at) && !at.empty()) {
            if (at[0] == 1) facts.description = CleanText(v.bytes, 200);
            else if (at[0] == 5) facts.name = CleanText(v.bytes);
            else if (at[0] == 7) services = v.number;
        } else if (Under(v.oid, kInterfaceName, &at) && at.size() == 1) {
            interfaceName[at[0]] = CleanText(v.bytes, 40);
        } else if (Under(v.oid, kInterfaceType, &at) && at.size() == 1) {
            if (Interface& i = interfaces[at[0]]; v.number == 71) i.medium = Medium::Wireless;
        } else if (Under(v.oid, kInterfaceSpeed, &at) && at.size() == 1) {
            // At its highest, it is that or more: ifHighSpeed says how much.
            if (Interface& i = interfaces[at[0]]; !i.speed && v.number >= 1000000 && v.number < 4294967295) i.speed = static_cast<int>(v.number / 1000000);
        } else if (Under(v.oid, kInterfaceHighSpeed, &at) && at.size() == 1) {
            if (Interface& i = interfaces[at[0]]; v.number > 0 && v.number <= kFastest) i.speed = static_cast<int>(v.number);
        } else if (Under(v.oid, kMau, &at) && at.size() == 2) {
            if (Interface& i = interfaces[at[0]]; i.medium == Medium::Unknown) i.medium = MediumOfMau(MauNumber(v.bytes));
        } else if (Under(v.oid, kLldpMau, &at) && at.size() == 1) {
            lldpMedium[at[0]] = MediumOfMau(v.number);
        } else if (Under(v.oid, kInterfaceMac, &at)) {
            const std::string mac = MacFromBytes(v.bytes);
            if (mac.empty()) continue;
            own.insert(mac);
            if (interfaceMac.empty()) interfaceMac = mac;
        } else if (Under(v.oid, kArp, &at) && at.size() == 5) {
            const std::string mac = MacFromBytes(v.bytes), address = AddressFromBytes(Bytes(at, 1, 4));
            if (!mac.empty() && !address.empty()) facts.addresses.emplace(mac, address);
        } else if (Under(v.oid, kBridgePort, &at) && at.size() == 1) {
            bridgePort[at[0]] = static_cast<uint32_t>(v.number);
        } else if (const bool vlan = Under(v.oid, kVlanTable, &at); vlan || Under(v.oid, kBridgeTable, &at)) {
            const std::string mac = MacFromBytes(Bytes(at, vlan ? 1 : 0, 6));
            if (!mac.empty() && v.number > 0) seenAt.emplace(mac, static_cast<uint32_t>(v.number));
            // Two are enough to know that it isn't the only one.
            if (auto& macs = learned[static_cast<uint32_t>(v.number)]; !mac.empty() && v.number > 0 && macs.size() < 2) macs.insert(mac);
        } else if (Under(v.oid, kPortVlan, &at) && at.size() == 1) {
            if (v.number >= 1 && v.number <= kMostVlan) portVlan[at[0]] = static_cast<int>(v.number);
        } else if (Under(v.oid, kVlanPorts, &at) && at.size() == 2) {  // time, VLAN
            vlanPorts[{false, at[1]}].first = v.bytes;
        } else if (Under(v.oid, kVlanUntagged, &at) && at.size() == 2) {
            vlanPorts[{false, at[1]}].second = v.bytes;
        } else if (Under(v.oid, kSetVlanPorts, &at) && at.size() == 1) {
            vlanPorts[{true, at[0]}].first = v.bytes;
        } else if (Under(v.oid, kSetVlanUntagged, &at) && at.size() == 1) {
            vlanPorts[{true, at[0]}].second = v.bytes;
        } else if (Under(v.oid, kTpPortName, &at) && at.size() == 1) {
            tpName[at[0]] = Lower(CleanText(v.bytes, 40));
        } else if (Under(v.oid, kTpPortVlan, &at) && at.size() == 1) {
            if (v.number >= 1 && v.number <= kMostVlan) tpVlan[at[0]] = static_cast<int>(v.number);
        } else if (Under(v.oid, kTpTagged, &at) && at.size() == 1) {
            tpTagged[at[0]] = PortList(v.bytes);
        } else if (Under(v.oid, kTpUntagged, &at) && at.size() == 1) {
            tpUntagged[at[0]] = PortList(v.bytes);
        } else if (Under(v.oid, kLldpLocal, &at)) {
            if (at.size() == 2 && at[0] == 2) facts.mac = MacFromBytes(v.bytes);
            else if (at.size() == 4 && at[0] == 7 && at[2] == 3) lldpPortId[at[3]] = CleanText(v.bytes, 40);
            else if (at.size() == 4 && at[0] == 7 && at[2] == 4) lldpPortText[at[3]] = CleanText(v.bytes, 40);
        } else if (Under(v.oid, kLldpRemote, &at) && at.size() == 4 && lldp.size() < kMostNeighbours) {  // column, time, port, index
            Neighbour& n = lldp[{at[2], at[3]}];
            if (at[0] == 5) {
                // A MAC address or a network address; the chassis's name otherwise. What it is comes in column 4, but
                // the form says it as well.
                if (v.bytes.size() == 6 && !MacFromBytes(v.bytes).empty()) n.mac = MacFromBytes(v.bytes);
                else if (v.bytes.size() == 5 && v.bytes[0] == 1) n.address = AddressFromBytes(v.bytes.substr(1));
            } else if (at[0] == 6) {
                farPortKind[{at[2], at[3]}] = v.number;
            } else if (at[0] == 7) {
                // Column 6, which comes before, says what it is: a MAC address isn't a port to look for.
                if (const auto kind = farPortKind.find({at[2], at[3]}); kind != farPortKind.end() && (kind->second == 5 || kind->second == 7))
                    n.farPort = CleanPort(v.bytes);
            } else if (at[0] == 8) {
                if (n.farPort.empty()) n.farPort = CleanPort(v.bytes);
            } else if (at[0] == 9) {
                n.name = CleanText(v.bytes);
            } else if (at[0] == 10) {
                n.description = CleanText(v.bytes, 200);
            } else if (at[0] == 12) {
                n.kind = KindFromCapabilities(v.bytes);
            }
        } else if (Under(v.oid, kLldpAddress, &at) && at.size() == 10 && at[4] == 1 && at[5] == 4) {  // column, time, port, index, IPv4
            const auto it = lldp.find({at[2], at[3]});
            if (it != lldp.end() && it->second.address.empty()) it->second.address = AddressFromBytes(Bytes(at, 6, 4));
        } else if (Under(v.oid, kCdp, &at) && at.size() == 3 && cdp.size() < kMostNeighbours) {  // column, interface, index
            Neighbour& n = cdp[{at[1], at[2]}];
            if (at[0] == 4) n.address = AddressFromBytes(v.bytes);
            else if (at[0] == 6) n.name = CleanText(v.bytes);
            else if (at[0] == 7) n.farPort = CleanPort(v.bytes);
            else if (at[0] == 8) n.description = CleanText(v.bytes, 200);
        }
    }
    if (facts.mac.empty()) facts.mac = interfaceMac;
    facts.kind = KindFromText(facts.description);
    if ((facts.kind == Kind::Unknown || facts.kind == Kind::Server) && !learned.empty()) facts.kind = Kind::Switch;
    if (facts.kind == Kind::Unknown && (services & 4)) facts.kind = Kind::Router;
    if (facts.kind == Kind::Unknown && (services & 2)) facts.kind = Kind::Switch;

    // A port that sends a VLAN on with its tag carries several. Without both lists, that can't be told from one that is in
    // a single VLAN, so neither is said.
    if (std::any_of(vlanPorts.begin(), vlanPorts.end(), [](const auto& v) { return !v.second.second.empty(); }))
        for (const auto& [port, vlan] : portVlan) {
            const size_t byte = (port - 1) / 8;
            const auto has = [&](const std::string& ports) { return byte < ports.size() && (static_cast<unsigned char>(ports[byte]) & (0x80 >> ((port - 1) % 8))); };
            const bool tagged = std::any_of(vlanPorts.begin(), vlanPorts.end(), [&](const auto& v) { return has(v.second.first) && !has(v.second.second); });
            const auto it = bridgePort.find(port);
            interfaces[it == bridgePort.end() ? port : it->second].vlan = tagged ? kTrunk : vlan;
        }

    // TP-Link's. The one VLAN that a port is in without a tag goes before the port's own, which some leave at 1.
    if (!tpUntagged.empty())
        for (const auto& [number, name] : tpName) {
            if (interfaces[number].vlan) continue;
            const auto in = [&](const auto& v) { return v.second.count(name) != 0; };
            const auto pvid = tpVlan.find(number);
            if (std::any_of(tpTagged.begin(), tpTagged.end(), in)) interfaces[number].vlan = kTrunk;
            else if (std::count_if(tpUntagged.begin(), tpUntagged.end(), in) != 1) interfaces[number].vlan = pvid == tpVlan.end() ? 0 : pvid->second;
            else if (const uint32_t vlan = std::find_if(tpUntagged.begin(), tpUntagged.end(), in)->first; vlan <= kMostVlan) interfaces[number].vlan = static_cast<int>(vlan);
        }

    const auto nameOf = [&](uint32_t interfaceNumber) {
        const auto it = interfaceName.find(interfaceNumber);
        return it != interfaceName.end() && !it->second.empty() ? it->second : "port " + std::to_string(interfaceNumber);
    };
    std::set<std::string> named;          // ports with a neighbour that names itself
    std::set<uint32_t> namedNumbers;      // LLDP's own numbers, which may be those of bridge ports or of interfaces
    const auto add = [&](Neighbour n) {
        if (n.name.empty() && n.mac.empty() && n.address.empty()) return;
        if (!n.mac.empty() && own.count(n.mac)) return;  // a loop back to itself
        // Two devices behind a port that passes LLDP on are both kept; the same one said twice (LLDP and CDP) isn't.
        for (Neighbour& have : facts.neighbours)
            if (have.port == n.port && ((!n.address.empty() && have.address == n.address) || (!n.name.empty() && have.name == n.name))) {
                if (have.description.empty()) have.description = n.description;
                if (have.farPort.empty()) have.farPort = n.farPort;
                if (have.medium == Medium::Unknown) have.medium = n.medium;
                if (!have.speed) have.speed = n.speed;
                if (!have.vlan) have.vlan = n.vlan;
                return;
            }
        if (const Kind byText = KindFromText(n.description); n.kind == Kind::Unknown || (byText == Kind::Router && n.kind == Kind::Switch))
            n.kind = byText;
        facts.neighbours.push_back(std::move(n));
    };
    // The interface of one of LLDP's ports: the one of its name; or, by its number, the only one that it can be.
    const auto interfaceOf = [&](uint32_t port) -> Interface* {
        const auto interfaceAt = [&](uint32_t number) -> Interface* {
            const auto it = interfaces.find(number);
            return it == interfaces.end() ? nullptr : &it->second;
        };
        for (const auto* names : {&lldpPortId, &lldpPortText})
            if (const auto name = names->find(port); name != names->end() && !name->second.empty())
                for (const auto& [number, text] : interfaceName)
                    if (text == name->second) return interfaceAt(number);
        const auto bridge = bridgePort.find(port);
        Interface *direct = interfaceAt(port), *bridged = bridge == bridgePort.end() ? nullptr : interfaceAt(bridge->second);
        return !direct ? bridged : !bridged || bridged == direct ? direct : nullptr;
    };
    for (const auto& [port, medium] : lldpMedium)
        if (Interface* i = interfaceOf(port); i && i->medium == Medium::Unknown) i->medium = medium;
    for (auto& [key, n] : lldp) {
        const uint32_t port = key.first;
        if (const Interface* i = interfaceOf(port)) {
            n.medium = i->medium;
            n.speed = i->speed;
            n.vlan = i->vlan;
        }
        if (const auto medium = lldpMedium.find(port); medium != lldpMedium.end() && n.medium == Medium::Unknown) n.medium = medium->second;
        if (const auto text = lldpPortText.find(port); text != lldpPortText.end() && !text->second.empty()) n.port = text->second;
        else if (const auto id = lldpPortId.find(port); id != lldpPortId.end() && !id->second.empty()) n.port = id->second;
        else n.port = "port " + std::to_string(port);
        if (const auto id = lldpPortId.find(port); id != lldpPortId.end()) named.insert(id->second);
        named.insert(n.port);
        namedNumbers.insert(port);
        add(n);
    }
    for (auto& [key, n] : cdp) {
        n.port = nameOf(key.first);
        if (const auto i = interfaces.find(key.first); i != interfaces.end()) {
            n.medium = i->second.medium;
            n.speed = i->second.speed;
            n.vlan = i->second.vlan;
        }
        named.insert(n.port);
        add(n);
    }
    for (const auto& [port, macs] : learned) {
        if (port == 0 || macs.size() != 1 || own.count(*macs.begin())) continue;
        const auto it = bridgePort.find(port);
        const std::string name = nameOf(it == bridgePort.end() ? port : it->second);
        if (named.count(name) || namedNumbers.count(port) || (it != bridgePort.end() && namedNumbers.count(it->second))) continue;
        const auto i = interfaces.find(it == bridgePort.end() ? port : it->second);
        const Interface on = i == interfaces.end() ? Interface{} : i->second;
        facts.learned.push_back({name, *macs.begin(), on.medium, on.speed, on.vlan});
    }
    for (const auto& [mac, port] : seenAt) {
        if (own.count(mac)) continue;
        const auto it = bridgePort.find(port);
        const uint32_t number = it == bridgePort.end() ? port : it->second;
        const auto i = interfaces.find(number);
        const Interface on = i == interfaces.end() ? Interface{} : i->second;
        facts.ports.push_back({mac, nameOf(number), on.medium, on.speed, on.vlan});
    }
    return facts;
}

Report SnmpReport(int device, const Facts& facts, const std::map<std::string, std::string>& addresses) {
    Report report;
    report.source = SnmpSource(device);
    report.self = device;
    report.ports = facts.ports;
    report.devices.push_back({facts.name, "", facts.mac, facts.description, facts.kind, false});
    const auto addressOf = [&](const std::string& mac) {
        const auto it = addresses.find(mac);
        return it == addresses.end() ? std::string() : it->second;
    };
    for (const Neighbour& n : facts.neighbours) {
        report.devices.push_back({n.name, n.address.empty() ? addressOf(n.mac) : n.address, n.mac, n.description, n.kind, false});
        report.links.push_back({0, report.devices.size() - 1, n.port, n.farPort, n.medium, n.speed, n.vlan});
    }
    for (const Learned& l : facts.learned) {
        report.devices.push_back({"", addressOf(l.mac), l.mac, "", Kind::Unknown, true});
        report.links.push_back({0, report.devices.size() - 1, l.port, "", l.medium, l.speed, l.vlan});
    }
    return report;
}

// --- Asking

namespace {

class Asker {
public:
    Asker(const SnmpLogin& login, const std::atomic<bool>& stop) : login_(login), stop_(stop) {
        BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(&id_), sizeof(id_), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
        BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(&salt_), sizeof(salt_), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
        id_ &= 0x3FFFFFFF;
    }
    ~Asker() {
        WipeString(engine_.authKey);
        WipeString(engine_.privacyKey);
        if (socket_ != INVALID_SOCKET) closesocket(socket_);
        if (started_) WSACleanup();
    }
    Asker(const Asker&) = delete;
    Asker& operator=(const Asker&) = delete;

    bool Open(const std::string& host, int port, std::string& error) {
        WSADATA data{};
        started_ = WSAStartup(MAKEWORD(2, 2), &data) == 0;
        addrinfo hints{}, *found = nullptr;
        hints.ai_family = AF_UNSPEC;
        hints.ai_socktype = SOCK_DGRAM;
        if (!started_ || getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &found) != 0 || !found) {
            error = "its name wasn't found. Check its address in the host lookup list.";
            return false;
        }
        // Connected, so that only what comes from that address and port is taken.
        socket_ = socket(found->ai_family, SOCK_DGRAM, IPPROTO_UDP);
        const bool ok = socket_ != INVALID_SOCKET && connect(socket_, found->ai_addr, static_cast<int>(found->ai_addrlen)) == 0;
        freeaddrinfo(found);
        if (!ok) {
            error = "there is no way to its network from this PC.";
            return false;
        }
        if (login_.version != 3) return true;
        // Which engine it is, and its clock: said in reply to a question without either.
        Pdu got;
        Engine from;
        if (!Exchange(Pdu{}, got, error, &from)) return false;
        if (from.id.size() < 5 || from.id.size() > 32) {
            error = "it answered, but not as SNMP version 3 does.";
            return false;
        }
        engine_ = from;
        return MakeKeys(login_, engine_, error);
    }

    // All the values under `root`. A part of the tree that the device doesn't have gives none.
    bool Walk(const Oid& root, std::vector<VarBind>& out, std::string& error) {
        Oid at = root;
        for (size_t count = 0; count < kMostValues;) {
            Pdu ask, got;
            ask.type = 0xA5;
            ask.values.push_back({at, 5, "", 0});
            if (!Exchange(ask, got, error, nullptr)) return false;
            if (got.status != 0) {
                if (got.status == 2) return true;  // noSuchName
                if (got.status != 16 && fewer_ < kTries - 1) {  // such as tooBig
                    ++fewer_;
                    continue;
                }
                error = got.status == 16 ? "it doesn't let this SNMP sign-in read it." :
                                           "it answered with SNMP error " + std::to_string(got.status) + ".";
                return false;
            }
            if (got.values.empty()) return true;
            for (VarBind& v : got.values) {
                // The end of this part; or not further on, which would go round for ever.
                if (!Under(v.oid, root) || v.type >= 0x80 || !(at < v.oid)) return true;
                at = v.oid;
                out.push_back(std::move(v));
                ++count;
            }
        }
        return true;
    }

private:
    // Sends a question and waits for its answer, again if none comes. With `discover`, version 3's first question.
    bool Exchange(Pdu ask, Pdu& got, std::string& error, Engine* discover) {
        bool clockSet = false;
        struct Sent {
            int32_t id, messageId;
            int fewer;
        };
        std::vector<Sent> sent;  // a late answer to an earlier try is as good
        const auto answered = [&](int32_t Sent::*which, int32_t id) {
            const auto it = std::find_if(sent.begin(), sent.end(), [&](const Sent& s) { return s.*which == id; });
            if (it == sent.end()) return false;
            fewer_ = it->fewer;
            return true;
        };
        const int from0 = fewer_;
        for (int attempt = 0; attempt < kTries; ++attempt) {
            const int fewer = std::min(from0 + attempt, kTries - 1);
            if (ask.type == 0xA5 || ask.type == 0xA1) {
                ask.type = kAtATime[fewer] > 1 ? 0xA5 : 0xA1;  // get-bulk or get-next
                ask.index = kAtATime[fewer] > 1 ? kAtATime[fewer] : 0;
            }
            ask.id = NextId();
            const int32_t messageId = NextId();
            sent.push_back({ask.id, messageId, fewer});
            const std::string message = login_.version == 3 ? EncodeV3(login_, engine_, messageId, ask, salt_++) : EncodeV2(login_.community, ask);
            if (message.empty()) {
                error = "Windows couldn't encrypt the question (is DES turned off by a policy?).";
                return false;
            }
            send(socket_, message.data(), static_cast<int>(message.size()), 0);
            const ULONGLONG until = GetTickCount64() + kWaitMs[attempt];
            bool again = false;
            while (!again) {
                if (stop_) {
                    error = "stopped.";
                    return false;
                }
                const ULONGLONG now = GetTickCount64();
                if (now >= until) break;
                fd_set set;
                FD_ZERO(&set);
                FD_SET(socket_, &set);
                const timeval wait{0, static_cast<long>(std::min<ULONGLONG>(until - now, 100)) * 1000};
                if (select(0, &set, nullptr, nullptr, &wait) <= 0) continue;
                static thread_local char buffer[65536];
                const int size = recv(socket_, buffer, sizeof(buffer), 0);
                if (size <= 0) {
                    // "Port unreachable" from the device: nothing listens there, so there is no use in waiting.
                    if (WSAGetLastError() == WSAECONNRESET) refused_ = true;
                    if (refused_) break;
                    continue;
                }
                const std::string_view answer(buffer, static_cast<size_t>(size));
                if (login_.version != 3) {
                    if (DecodeV2(answer, login_.community, got) && got.type == 0xA2 && answered(&Sent::id, got.id)) return true;
                    continue;
                }
                int32_t gotId = 0;
                Engine from;
                bool isSigned = false;
                const V3 read = DecodeV3(answer, login_, engine_, got, gotId, from, isSigned);
                if (read != V3::Ok || !answered(&Sent::messageId, gotId)) continue;
                if (got.type == 0xA2 && !discover && answered(&Sent::id, got.id)) return true;
                if (got.type != 0xA8) continue;
                if (discover) {
                    *discover = from;
                    return true;
                }
                // Why it didn't take the question (RFC 3414, 5): usmStats 1 to 6.
                const Oid stats = {1, 3, 6, 1, 6, 3, 15, 1, 1};
                Oid which;
                const uint32_t reason = !got.values.empty() && Under(got.values[0].oid, stats, &which) && !which.empty() ? which[0] : 0;
                if (reason == 2 && isSigned && !clockSet) {  // its clock has moved on
                    engine_.boots = from.boots;
                    engine_.time = from.time;
                    clockSet = again = true;
                    --attempt;
                    continue;
                }
                error = reason == 1 ? "it doesn't support that kind of SNMP sign-in. Check the authentication and privacy settings."
                        : reason == 3 ? "it doesn't know that SNMP user name."
                        : reason == 5 ? "it refused SNMP's authentication password (or the kind of authentication is another)."
                        : reason == 6 ? "it couldn't decrypt the question. Check SNMP's privacy password and kind."
                                      : "it refused the question (SNMP report " + std::to_string(reason) + ").";
                return false;
            }
            if (refused_) break;
        }
        error = refused_ ? "nothing answers SNMP there. Turn SNMP on in its settings, and check the port."
                : login_.version == 3
                    ? "it didn't answer. Check that SNMP version 3 is on, and that it lets this PC ask."
                    : "it didn't answer. Check that SNMP version 2c is on, that the community is right, and that it lets this PC ask.";
        return false;
    }
    int32_t NextId() { return static_cast<int32_t>(id_ = (id_ + 1) & 0x3FFFFFFF); }

    const SnmpLogin& login_;
    const std::atomic<bool>& stop_;
    Engine engine_;
    SOCKET socket_ = INVALID_SOCKET;
    bool started_ = false, refused_ = false;
    int fewer_ = 0;  // how far down kAtATime this device needs
    uint32_t id_ = 0;
    uint64_t salt_ = 0;
};

}  // namespace

bool AskSnmp(const std::string& host, int port, const SnmpLogin& login, const std::atomic<bool>& stop, Facts& facts, std::string& error) {
    Asker asker(login, stop);
    if (!asker.Open(host, port, error)) return false;
    std::vector<VarBind> values;
    std::string why, missing;
    int failed = 0;
    bool vlans = false;
    for (const Oid& root : FactRoots()) {
        if (vlans && Under(root, {1, 3, 6, 1, 2, 1, 17, 7, 1, 4})) continue;
        if (asker.Walk(root, values, why)) {
            if (root != kSystem) continue;
            // The maker's own, before the standard ones for the same, which aren't needed then. Not every model has them.
            for (const Oid& own : VendorRoots(std::vector<VarBind>(values))) {
                const size_t before = values.size();
                if (!asker.Walk(own, values, why)) break;
                vlans = own == kTpUntagged && values.size() > before;
            }
            if (stop) {
                error = why;
                return false;
            }
            continue;
        }
        if (stop || values.empty()) {
            error = why;
            return false;
        }
        if (root == kCdp) continue;  // Cisco's own: some others don't even say that they don't have it
        missing += (missing.empty() ? "" : ", ") + OidText(root);
        if (++failed == 2) break;  // it has gone, or lets nothing more be read
    }
    if (failed) error = "it answered, but not about all of it (" + missing + "): " + why;
    if (values.empty()) {
        error = "it answered, but has nothing for this SNMP sign-in to read.";
        return false;
    }
    facts = ReadFacts(values);
    return true;
}

}  // namespace tn::netmap
