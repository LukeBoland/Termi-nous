#include "Rfb.h"

#include <algorithm>
#include <cstring>

#include "Win32Common.h"

#include <bcrypt.h>

#pragma comment(lib, "bcrypt.lib")

namespace tn {

namespace {

enum : int32_t {
    kRaw = 0, kCopyRect = 1, kRre = 2, kHextile = 5, kZrle = 16,
    kDesktopSize = -223, kLastRect = -224,
};

bool ReadU8(RfbReader& in, uint8_t& v) { return in.Read(&v, 1); }
bool ReadU16(RfbReader& in, uint16_t& v) {
    uint8_t b[2];
    if (!in.Read(b, 2)) return false;
    v = static_cast<uint16_t>(b[0] << 8 | b[1]);
    return true;
}
bool ReadU32(RfbReader& in, uint32_t& v) {
    uint8_t b[4];
    if (!in.Read(b, 4)) return false;
    v = static_cast<uint32_t>(b[0]) << 24 | static_cast<uint32_t>(b[1]) << 16 | static_cast<uint32_t>(b[2]) << 8 | b[3];
    return true;
}
// A pixel in the format asked for: 32 bits, little-endian, red in bits 16-23.
bool ReadPixel(RfbReader& in, uint32_t& v) {
    uint8_t b[4];
    if (!in.Read(b, 4)) return false;
    v = static_cast<uint32_t>(b[2]) << 16 | static_cast<uint32_t>(b[1]) << 8 | b[0];
    return true;
}
uint32_t PixelAt(const uint8_t* b) { return static_cast<uint32_t>(b[2]) << 16 | static_cast<uint32_t>(b[1]) << 8 | b[0]; }

// Text the server sends with a length before it (reasons, the desktop's name), up to `limit` bytes kept.
bool ReadString(RfbReader& in, std::string& s, uint32_t limit = 4096) {
    uint32_t n = 0;
    if (!ReadU32(in, n) || n > (16u << 20)) return false;  // the rest is read past, but not for ever
    s.clear();
    char buffer[4096];
    while (n > 0) {
        const uint32_t chunk = std::min<uint32_t>(n, sizeof(buffer));
        if (!in.Read(buffer, chunk)) return false;
        if (s.size() < limit) s.append(buffer, std::min<size_t>(chunk, limit - s.size()));
        n -= chunk;
    }
    return true;
}

void PutU16(std::string& s, int v) {
    s += static_cast<char>((v >> 8) & 0xFF);
    s += static_cast<char>(v & 0xFF);
}
void PutU32(std::string& s, uint32_t v) {
    s += static_cast<char>(v >> 24);
    s += static_cast<char>((v >> 16) & 0xFF);
    s += static_cast<char>((v >> 8) & 0xFF);
    s += static_cast<char>(v & 0xFF);
}

bool Inside(const RfbScreen& screen, int x, int y, int w, int h) {
    return x >= 0 && y >= 0 && w >= 0 && h >= 0 && x + w <= screen.width && y + h <= screen.height;
}

void Fill(RfbScreen& screen, int x, int y, int w, int h, uint32_t colour) {
    for (int row = y; row < y + h; ++row)
        std::fill_n(screen.pixels.begin() + static_cast<ptrdiff_t>(row) * screen.width + x, w, colour);
}

// Rows of pixels straight into the screen.
bool ReadPixels(RfbReader& in, RfbScreen& screen, int x, int y, int w, int h) {
    std::vector<uint8_t> row(static_cast<size_t>(w) * 4);
    for (int r = 0; r < h; ++r) {
        if (w > 0 && !in.Read(row.data(), row.size())) return false;
        uint32_t* to = screen.pixels.data() + static_cast<ptrdiff_t>(y + r) * screen.width + x;
        for (int i = 0; i < w; ++i) to[i] = PixelAt(row.data() + static_cast<size_t>(i) * 4);
    }
    return true;
}

std::string SecurityName(int type) {
    switch (type) {
        case 5: return "RA2";
        case 16: return "Tight";
        case 18: return "TLS";
        case 19: return "VeNCrypt";
        case 30: return "Apple Remote Desktop";
        default: return std::to_string(type);
    }
}

bool Hextile(RfbReader& in, RfbScreen& screen, int x, int y, int w, int h, std::string& error) {
    uint32_t bg = 0, fg = 0;
    for (int ty = y; ty < y + h; ty += 16) {
        const int th = std::min(16, y + h - ty);
        for (int tx = x; tx < x + w; tx += 16) {
            const int tw = std::min(16, x + w - tx);
            uint8_t sub = 0;
            if (!ReadU8(in, sub)) return false;
            if (sub & 1) {  // raw
                if (!ReadPixels(in, screen, tx, ty, tw, th)) return false;
                continue;
            }
            if ((sub & 2) && !ReadPixel(in, bg)) return false;
            Fill(screen, tx, ty, tw, th, bg);
            if ((sub & 4) && !ReadPixel(in, fg)) return false;
            if (!(sub & 8)) continue;
            uint8_t count = 0;
            if (!ReadU8(in, count)) return false;
            for (int i = 0; i < count; ++i) {
                uint32_t colour = fg;
                if ((sub & 16) && !ReadPixel(in, colour)) return false;
                uint8_t xy = 0, wh = 0;
                if (!ReadU8(in, xy) || !ReadU8(in, wh)) return false;
                const int sx = xy >> 4, sy = xy & 15, sw = (wh >> 4) + 1, sh = (wh & 15) + 1;
                if (sx + sw > tw || sy + sh > th) {
                    error = "The server sent a Hextile piece outside its tile.";
                    return false;
                }
                Fill(screen, tx + sx, ty + sy, sw, sh, colour);
            }
        }
    }
    return true;
}


// ZRLE: the rectangle's zlib data, decompressed, as 64x64 tiles of 3-byte pixels.
class ZrleData {
public:
    ZrleData(const std::vector<uint8_t>& d) : d_(d) {}
    bool Byte(uint8_t& v) {
        if (at_ >= d_.size()) return false;
        v = d_[at_++];
        return true;
    }
    bool Pixel(uint32_t& v) {  // the pixel's three low bytes, least significant first
        if (d_.size() - at_ < 3) return false;
        v = static_cast<uint32_t>(d_[at_ + 2]) << 16 | static_cast<uint32_t>(d_[at_ + 1]) << 8 | d_[at_];
        at_ += 3;
        return true;
    }
    bool Run(size_t& length) {  // 1 + the bytes, while they are 255
        length = 1;
        uint8_t b = 0;
        do {
            if (!Byte(b)) return false;
            length += b;
        } while (b == 255);
        return true;
    }

private:
    const std::vector<uint8_t>& d_;
    size_t at_ = 0;
};

bool Zrle(RfbReader& in, RfbScreen& screen, int x, int y, int w, int h, Inflater* zlib, std::string& error) {
    uint32_t length = 0;
    if (!ReadU32(in, length)) return false;
    if (length > (64u << 20)) {
        error = "The server sent a ZRLE rectangle too big to take.";
        return false;
    }
    std::vector<uint8_t> packed(length), data;
    if (length && !in.Read(packed.data(), length)) return false;
    if (!zlib) {
        error = "ZRLE was sent without a zlib stream to read it with.";
        return false;
    }
    // The most its tiles can take: runs of one pixel each (4 bytes), and a palette for every tile.
    const size_t most = static_cast<size_t>(w) * h * 4 + (static_cast<size_t>(w) / 64 + 1) * (static_cast<size_t>(h) / 64 + 1) * 400 + 65536;
    if (!zlib->Feed(packed.data(), packed.size(), data, error, most)) {
        error = "The server's ZRLE data couldn't be decompressed: " + error;
        return false;
    }
    ZrleData z(data);
    const auto bad = [&] {
        error = "The server's ZRLE data is cut short or invalid.";
        return false;
    };
    uint32_t palette[128];
    for (int ty = y; ty < y + h; ty += 64) {
        const int th = std::min(64, y + h - ty);
        for (int tx = x; tx < x + w; tx += 64) {
            const int tw = std::min(64, x + w - tx);
            const size_t count = static_cast<size_t>(tw) * th;
            const auto at = [&](size_t i) -> uint32_t& {
                return screen.pixels[static_cast<size_t>(ty + static_cast<int>(i) / tw) * screen.width + tx + static_cast<int>(i) % tw];
            };
            uint8_t sub = 0;
            if (!z.Byte(sub)) return bad();
            if (sub == 0) {  // raw
                for (size_t i = 0; i < count; ++i)
                    if (!z.Pixel(at(i))) return bad();
            } else if (sub == 1) {  // one colour
                uint32_t c = 0;
                if (!z.Pixel(c)) return bad();
                Fill(screen, tx, ty, tw, th, c);
            } else if (sub <= 16) {  // a palette, and packed indexes
                for (int i = 0; i < sub; ++i)
                    if (!z.Pixel(palette[i])) return bad();
                const int bits = sub == 2 ? 1 : sub <= 4 ? 2 : 4;
                for (int row = 0; row < th; ++row) {
                    uint8_t b = 0;
                    int left = 0;
                    for (int col = 0; col < tw; ++col) {
                        if (left == 0) {
                            if (!z.Byte(b)) return bad();
                            left = 8;
                        }
                        left -= bits;
                        const int index = (b >> left) & ((1 << bits) - 1);
                        if (index >= sub) return bad();
                        at(static_cast<size_t>(row) * tw + col) = palette[index];
                    }
                }
            } else if (sub == 128) {  // runs of colours
                for (size_t i = 0; i < count;) {
                    uint32_t c = 0;
                    size_t run = 0;
                    if (!z.Pixel(c) || !z.Run(run) || run > count - i) return bad();
                    while (run--) at(i++) = c;
                }
            } else if (sub >= 130) {  // a palette, and runs of its colours
                const int n = sub - 128;
                for (int i = 0; i < n; ++i)
                    if (!z.Pixel(palette[i])) return bad();
                for (size_t i = 0; i < count;) {
                    uint8_t index = 0;
                    if (!z.Byte(index)) return bad();
                    size_t run = 1;
                    if ((index & 128) && !z.Run(run)) return bad();
                    index &= 127;
                    if (index >= n || run > count - i) return bad();
                    while (run--) at(i++) = palette[index];
                }
            } else {
                error = "The server's ZRLE data has a tile of a kind that isn't defined (" + std::to_string(sub) + ").";
                return false;
            }
        }
    }
    return true;
}

}  // namespace

void RfbScreen::Resize(int w, int h) {
    width = w;
    height = h;
    pixels.assign(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
}

std::string RfbClientVersion(const std::string& server, int* minor) {
    if (server.size() != 12 || server.compare(0, 4, "RFB ") != 0 || server[7] != '.' || server[11] != '\n') return {};
    for (int i : {4, 5, 6, 8, 9, 10})
        if (server[static_cast<size_t>(i)] < '0' || server[static_cast<size_t>(i)] > '9') return {};
    const int major = std::stoi(server.substr(4, 3)), min = std::stoi(server.substr(8, 3));
    if (major < 3) return {};
    // 3.3 and 3.7 as they are; anything later (3.8, Apple's 3.889, 4.x) as 3.8; others (3.4, 3.5, 3.6) as 3.3.
    int answer = 3;
    if (major > 3 || min >= 8) answer = 8;
    else if (min == 7) answer = 7;
    if (minor) *minor = answer;
    return "RFB 003.00" + std::to_string(answer) + "\n";
}

bool VncAuthResponse(const uint8_t challenge[16], const std::string& password, uint8_t response[16]) {
    uint8_t key[8] = {};
    for (size_t i = 0; i < 8 && i < password.size(); ++i) {
        uint8_t b = static_cast<uint8_t>(password[i]), r = 0;
        for (int bit = 0; bit < 8; ++bit) r = static_cast<uint8_t>(r | ((b >> bit) & 1) << (7 - bit));
        key[i] = r;
    }
    bool ok = false;
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_KEY_HANDLE handle = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_DES_ALGORITHM, nullptr, 0) >= 0 &&
        BCryptSetProperty(alg, BCRYPT_CHAINING_MODE, reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_ECB)),
                          sizeof(BCRYPT_CHAIN_MODE_ECB), 0) >= 0 &&
        BCryptGenerateSymmetricKey(alg, &handle, nullptr, 0, key, sizeof(key), 0) >= 0) {
        uint8_t in[16];
        std::memcpy(in, challenge, 16);
        ULONG done = 0;
        ok = BCryptEncrypt(handle, in, 16, nullptr, nullptr, 0, response, 16, &done, 0) >= 0 && done == 16;
    }
    if (handle) BCryptDestroyKey(handle);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    SecureZeroMemory(key, sizeof(key));
    return ok;
}

RfbHandshakeResult RfbHandshake(RfbReader& in, RfbWriter& out, const RfbPasswordFn& password, RfbServerInfo& info,
                                std::string& error) {
    char version[12];
    if (!in.Read(version, sizeof(version))) {
        error = "The connection was closed before the server said anything (is a VNC server running there?).";
        return RfbHandshakeResult::Failed;
    }
    int minor = 0;
    const std::string answer = RfbClientVersion(std::string(version, sizeof(version)), &minor);
    if (answer.empty()) {
        error = "This isn't a VNC server.";
        return RfbHandshakeResult::Failed;
    }
    if (!out.Write(answer.data(), answer.size())) {
        error = "The connection ended.";
        return RfbHandshakeResult::Failed;
    }

    // Which sign-in: none, or VNC's password.
    int security = 0;
    const auto refused = [&](const char* what) {
        std::string reason;
        ReadString(in, reason);
        error = std::string(what) + (reason.empty() ? "" : ": " + reason);
        return RfbHandshakeResult::Failed;
    };
    if (minor == 3) {
        uint32_t type = 0;
        if (!ReadU32(in, type)) {
            error = "The connection ended during the sign-in.";
            return RfbHandshakeResult::Failed;
        }
        if (type == 0) return refused("The server refused the connection");
        security = static_cast<int>(type);
    } else {
        uint8_t count = 0;
        if (!ReadU8(in, count)) {
            error = "The connection ended during the sign-in.";
            return RfbHandshakeResult::Failed;
        }
        if (count == 0) return refused("The server refused the connection");
        std::vector<uint8_t> types(count);
        if (!in.Read(types.data(), types.size())) {
            error = "The connection ended during the sign-in.";
            return RfbHandshakeResult::Failed;
        }
        if (std::find(types.begin(), types.end(), 1) != types.end()) security = 1;
        else if (std::find(types.begin(), types.end(), 2) != types.end()) security = 2;
        if (security == 0) {
            std::string names;
            for (uint8_t t : types) names += (names.empty() ? "" : ", ") + SecurityName(t);
            error = "The server wants a kind of sign-in that isn't supported (" + names +
                    "). Set it to use a VNC password, or none.";
            return RfbHandshakeResult::Failed;
        }
        const uint8_t chosen = static_cast<uint8_t>(security);
        if (!out.Write(&chosen, 1)) {
            error = "The connection ended.";
            return RfbHandshakeResult::Failed;
        }
    }
    if (security != 1 && security != 2) {
        error = "The server wants a kind of sign-in that isn't supported (" + SecurityName(security) + ").";
        return RfbHandshakeResult::Failed;
    }
    if (security == 2) {
        uint8_t challenge[16], response[16];
        if (!in.Read(challenge, sizeof(challenge))) {
            error = "The connection ended during the sign-in.";
            return RfbHandshakeResult::Failed;
        }
        std::string secret;
        if (!password || !password(secret)) {
            SecureZeroMemory(secret.data(), secret.size());
            error = "No password was given.";
            return RfbHandshakeResult::Cancelled;
        }
        const bool made = VncAuthResponse(challenge, secret, response);
        SecureZeroMemory(secret.data(), secret.size());
        if (!made) {
            error = "Windows' DES, which VNC passwords need, isn't available.";
            return RfbHandshakeResult::Failed;
        }
        if (!out.Write(response, sizeof(response))) {
            error = "The connection ended.";
            return RfbHandshakeResult::Failed;
        }
    }
    if (minor >= 8 || security == 2) {
        uint32_t result = 0;
        if (!ReadU32(in, result)) {
            error = security == 2 ? "The server closed the connection: the password may be wrong."
                                  : "The connection ended during the sign-in.";
            return security == 2 ? RfbHandshakeResult::WrongPassword : RfbHandshakeResult::Failed;
        }
        if (result != 0) {
            std::string reason;
            if (minor >= 8) ReadString(in, reason);
            if (security == 2) {
                error = "The password was refused" + (reason.empty() ? std::string(".") : ": " + reason);
                return RfbHandshakeResult::WrongPassword;
            }
            error = "The server refused the sign-in" + (reason.empty() ? std::string(".") : ": " + reason);
            return RfbHandshakeResult::Failed;
        }
    }

    // Shared, so other viewers stay connected.
    const uint8_t shared = 1;
    if (!out.Write(&shared, 1)) {
        error = "The connection ended.";
        return RfbHandshakeResult::Failed;
    }
    uint16_t w = 0, h = 0;
    uint8_t format[16];
    if (!ReadU16(in, w) || !ReadU16(in, h) || !in.Read(format, sizeof(format)) || !ReadString(in, info.name, 256)) {
        error = "The connection ended before the server described its screen.";
        return RfbHandshakeResult::Failed;
    }
    if (w == 0 || h == 0 || w > kRfbMaxSide || h > kRfbMaxSide) {
        error = "The server's screen is " + std::to_string(w) + " x " + std::to_string(h) + ", which can't be shown.";
        return RfbHandshakeResult::Failed;
    }
    info.width = w;
    info.height = h;
    const std::string setup = RfbSetPixelFormat() + RfbSetEncodings() + RfbUpdateRequest(false, 0, 0, w, h);
    if (!out.Write(setup.data(), setup.size())) {
        error = "The connection ended.";
        return RfbHandshakeResult::Failed;
    }
    return RfbHandshakeResult::Ok;
}

bool RfbReadServerMessage(RfbReader& in, RfbScreen& screen, RfbServerEvent& event, std::string& error, Inflater* zlib) {
    event = RfbServerEvent{};
    uint8_t type = 0;
    if (!ReadU8(in, type)) {
        error = "The connection ended.";
        return false;
    }
    const auto ended = [&] {
        error = "The connection ended.";
        return false;
    };
    switch (type) {
        case 0: {  // FramebufferUpdate
            event.type = RfbServerEvent::Update;
            uint8_t pad = 0;
            uint16_t count = 0;
            if (!ReadU8(in, pad) || !ReadU16(in, count)) return ended();
            for (int i = 0; i < count; ++i) {
                uint16_t x = 0, y = 0, w = 0, h = 0;
                uint32_t encoding = 0;
                if (!ReadU16(in, x) || !ReadU16(in, y) || !ReadU16(in, w) || !ReadU16(in, h) || !ReadU32(in, encoding))
                    return ended();
                const int32_t enc = static_cast<int32_t>(encoding);
                if (enc == kLastRect) break;
                if (enc == kDesktopSize) {
                    if (w == 0 || h == 0 || w > kRfbMaxSide || h > kRfbMaxSide) {
                        error = "The server's screen changed to a size that can't be shown.";
                        return false;
                    }
                    screen.Resize(w, h);
                    event.resized = true;
                    continue;
                }
                if (!Inside(screen, x, y, w, h)) {
                    error = "The server sent a change outside its screen.";
                    return false;
                }
                switch (enc) {
                    case kRaw:
                        if (!ReadPixels(in, screen, x, y, w, h)) return ended();
                        break;
                    case kCopyRect: {
                        uint16_t sx = 0, sy = 0;
                        if (!ReadU16(in, sx) || !ReadU16(in, sy)) return ended();
                        if (!Inside(screen, sx, sy, w, h)) {
                            error = "The server copied from outside its screen.";
                            return false;
                        }
                        // Through a copy, as the two places can overlap.
                        std::vector<uint32_t> copy(static_cast<size_t>(w) * h);
                        for (int r = 0; r < h; ++r)
                            std::copy_n(screen.pixels.begin() + static_cast<ptrdiff_t>(sy + r) * screen.width + sx, w,
                                        copy.begin() + static_cast<ptrdiff_t>(r) * w);
                        for (int r = 0; r < h; ++r)
                            std::copy_n(copy.begin() + static_cast<ptrdiff_t>(r) * w, w,
                                        screen.pixels.begin() + static_cast<ptrdiff_t>(y + r) * screen.width + x);
                        break;
                    }
                    case kRre: {
                        uint32_t pieces = 0, bg = 0;
                        if (!ReadU32(in, pieces) || !ReadPixel(in, bg)) return ended();
                        Fill(screen, x, y, w, h, bg);
                        for (uint32_t p = 0; p < pieces; ++p) {
                            uint32_t colour = 0;
                            uint16_t px = 0, py = 0, pw = 0, ph = 0;
                            if (!ReadPixel(in, colour) || !ReadU16(in, px) || !ReadU16(in, py) || !ReadU16(in, pw) ||
                                !ReadU16(in, ph))
                                return ended();
                            if (px + pw > w || py + ph > h) {
                                error = "The server sent an RRE piece outside its rectangle.";
                                return false;
                            }
                            Fill(screen, x + px, y + py, pw, ph, colour);
                        }
                        break;
                    }
                    case kZrle:
                        if (!Zrle(in, screen, x, y, w, h, zlib, error)) {
                            if (error.empty()) error = "The connection ended.";
                            return false;
                        }
                        break;
                    case kHextile:
                        if (!Hextile(in, screen, x, y, w, h, error)) {
                            if (error.empty()) error = "The connection ended.";
                            return false;
                        }
                        break;
                    default:
                        error = "The server sent an encoding that wasn't asked for (" + std::to_string(enc) + ").";
                        return false;
                }
                event.changed.push_back({x, y, w, h});
            }
            return true;
        }
        case 1: {  // SetColourMapEntries: not used with true colour, but read past
            event.type = RfbServerEvent::Colours;
            uint8_t pad = 0;
            uint16_t first = 0, n = 0;
            if (!ReadU8(in, pad) || !ReadU16(in, first) || !ReadU16(in, n)) return ended();
            std::vector<uint8_t> skip(static_cast<size_t>(n) * 6);
            if (!skip.empty() && !in.Read(skip.data(), skip.size())) return ended();
            return true;
        }
        case 2: event.type = RfbServerEvent::Bell; return true;
        case 3: {  // ServerCutText
            event.type = RfbServerEvent::CutText;
            uint8_t pad[3];
            if (!in.Read(pad, 3) || !ReadString(in, event.cutText, 1 << 20)) return ended();
            return true;
        }
        default:
            error = "The server sent a message this client doesn't know (" + std::to_string(type) + ").";
            return false;
    }
}

std::string RfbSetPixelFormat() {
    std::string s;
    s += '\0';                  // SetPixelFormat
    s.append(3, '\0');          // padding
    s += static_cast<char>(32); // bits per pixel
    s += static_cast<char>(24); // depth
    s += '\0';                  // little-endian
    s += '\1';                  // true colour
    PutU16(s, 255);             // red, green, blue maximums
    PutU16(s, 255);
    PutU16(s, 255);
    s += static_cast<char>(16); // shifts
    s += static_cast<char>(8);
    s += '\0';
    s.append(3, '\0');          // padding
    return s;
}

std::string RfbSetEncodings() {
    const int32_t encodings[] = {kZrle, kCopyRect, kHextile, kRre, kRaw, kDesktopSize, kLastRect};
    std::string s;
    s += '\2';
    s += '\0';
    PutU16(s, static_cast<int>(std::size(encodings)));
    for (int32_t e : encodings) PutU32(s, static_cast<uint32_t>(e));
    return s;
}

std::string RfbUpdateRequest(bool incremental, int x, int y, int width, int height) {
    std::string s;
    s += '\3';
    s += incremental ? '\1' : '\0';
    PutU16(s, x);
    PutU16(s, y);
    PutU16(s, width);
    PutU16(s, height);
    return s;
}

std::string RfbKeyEvent(bool down, uint32_t keysym) {
    std::string s;
    s += '\4';
    s += down ? '\1' : '\0';
    s.append(2, '\0');
    PutU32(s, keysym);
    return s;
}

std::string RfbPointerEvent(int buttons, int x, int y) {
    std::string s;
    s += '\5';
    s += static_cast<char>(buttons & 0xFF);
    PutU16(s, std::clamp(x, 0, 0xFFFF));
    PutU16(s, std::clamp(y, 0, 0xFFFF));
    return s;
}

std::string RfbClientCutText(const std::string& latin1) {
    std::string s;
    s += '\6';
    s.append(3, '\0');
    PutU32(s, static_cast<uint32_t>(latin1.size()));
    s += latin1;
    return s;
}

uint32_t KeysymForVirtualKey(unsigned vk, bool extended) {
    if (vk >= VK_F1 && vk <= VK_F24) return 0xFFBE + (vk - VK_F1);
    switch (vk) {
        case VK_BACK: return 0xFF08;
        case VK_TAB: return 0xFF09;
        case VK_RETURN: return extended ? 0xFF8D : 0xFF0D;
        case VK_ESCAPE: return 0xFF1B;
        case VK_INSERT: return 0xFF63;
        case VK_DELETE: return 0xFFFF;
        case VK_HOME: return 0xFF50;
        case VK_END: return 0xFF57;
        case VK_PRIOR: return 0xFF55;
        case VK_NEXT: return 0xFF56;
        case VK_LEFT: return 0xFF51;
        case VK_UP: return 0xFF52;
        case VK_RIGHT: return 0xFF53;
        case VK_DOWN: return 0xFF54;
        case VK_LSHIFT: return 0xFFE1;
        case VK_RSHIFT: return 0xFFE2;
        case VK_SHIFT: return 0xFFE1;
        case VK_LCONTROL: return 0xFFE3;
        case VK_RCONTROL: return 0xFFE4;
        case VK_CONTROL: return extended ? 0xFFE4 : 0xFFE3;
        case VK_LMENU: return 0xFFE9;
        case VK_RMENU: return 0xFFEA;
        case VK_MENU: return extended ? 0xFFEA : 0xFFE9;
        case VK_LWIN: return 0xFFEB;
        case VK_RWIN: return 0xFFEC;
        case VK_APPS: return 0xFF67;
        case VK_CAPITAL: return 0xFFE5;
        case VK_NUMLOCK: return 0xFF7F;
        case VK_SCROLL: return 0xFF14;
        case VK_PAUSE: return 0xFF13;
        case VK_SNAPSHOT: return 0xFF61;
        default: return 0;
    }
}

uint32_t KeysymForChar(char32_t c) {
    if ((c >= 0x20 && c <= 0x7E) || (c >= 0xA0 && c <= 0xFF)) return static_cast<uint32_t>(c);
    if (c < 0x100) return 0;  // control characters
    return 0x01000000u | static_cast<uint32_t>(c);
}

std::string Utf16ToRfbText(const std::wstring& text) {
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        const wchar_t c = text[i];
        if (c == L'\r') {
            if (i + 1 < text.size() && text[i + 1] == L'\n') continue;
            out += '\n';
        } else if (c >= 0xD800 && c <= 0xDBFF) {
            out += '?';
            if (i + 1 < text.size() && text[i + 1] >= 0xDC00 && text[i + 1] <= 0xDFFF) ++i;
        } else {
            out += c <= 0xFF ? static_cast<char>(c) : '?';
        }
    }
    return out;
}

std::wstring RfbTextToUtf16(const std::string& latin1) {
    std::wstring out;
    out.reserve(latin1.size());
    for (size_t i = 0; i < latin1.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(latin1[i]);
        if (c == '\r' && i + 1 < latin1.size() && latin1[i + 1] == '\n') continue;
        if (c == '\n') out += L"\r\n";
        else out += static_cast<wchar_t>(c);
    }
    return out;
}

}  // namespace tn
