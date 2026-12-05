// The VNC protocol (RFB, RFC 6143), without the network: the handshake and sign-in, the screen updates the client
// understands (ZRLE, Raw, CopyRect, RRE, Hextile, and the screen changing size), the messages it sends, and keys as X keysyms.
// Bytes come from an RfbReader and go to an RfbWriter, so that all of it can be tested without a server.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "Inflate.h"

namespace tn {

class RfbReader {
public:
    virtual ~RfbReader() = default;
    // Exactly `size` bytes, or false if the connection ended or failed first.
    virtual bool Read(void* data, size_t size) = 0;
};

class RfbWriter {
public:
    virtual ~RfbWriter() = default;
    virtual bool Write(const void* data, size_t size) = 0;
};

// The remote screen, as 32-bit pixels 0x00RRGGBB, top row first: as a Windows 32-bit DIB has them.
struct RfbScreen {
    int width = 0, height = 0;
    std::vector<uint32_t> pixels;
    void Resize(int w, int h);
};

struct RfbRect {
    int x = 0, y = 0, width = 0, height = 0;
};

// The largest screen accepted, each way.
inline constexpr int kRfbMaxSide = 16384;

// The version to answer the server's 12-byte "RFB 003.00x\n" with (3.3, 3.7 or 3.8), and its minor number; empty if
// what the server sent isn't a version.
std::string RfbClientVersion(const std::string& server, int* minor);

// VNC authentication's answer to the server's 16-byte challenge: DES with the password (its first 8 bytes, each with
// its bits reversed, as VNC does) as the key. False if Windows' DES isn't there.
bool VncAuthResponse(const uint8_t challenge[16], const std::string& password, uint8_t response[16]);

struct RfbServerInfo {
    int width = 0, height = 0;
    std::string name;
};

// Asks for the password when the server wants one: false to give up.
using RfbPasswordFn = std::function<bool(std::string& password)>;

enum class RfbHandshakeResult { Ok, Failed, WrongPassword, Cancelled };

// From the server's version to its ServerInit, then the pixel format and encodings this client wants and a first
// request for the whole screen. `error` says why when it isn't Ok.
RfbHandshakeResult RfbHandshake(RfbReader& in, RfbWriter& out, const RfbPasswordFn& password, RfbServerInfo& info,
                                std::string& error);

// What one message from the server did.
struct RfbServerEvent {
    enum Type { Update, Bell, CutText, Colours } type = Update;
    std::vector<RfbRect> changed;  // for Update: where the screen changed
    bool resized = false;          // for Update: the screen's size changed (everything changed)
    std::string cutText;           // for CutText: the server's clipboard, in Latin-1 as the protocol has it
};

// Reads one message from the server, applying a screen update to `screen` (kept as big as the server's screen). ZRLE
// needs the connection's zlib stream, `zlib`, kept from one message to the next (and reset for a new connection).
// False with why if it can't be read or makes no sense.
bool RfbReadServerMessage(RfbReader& in, RfbScreen& screen, RfbServerEvent& event, std::string& error,
                          Inflater* zlib = nullptr);

// The client's messages.
std::string RfbSetPixelFormat();  // 32 bits a pixel, true colour, 0x00RRGGBB little-endian
std::string RfbSetEncodings();    // ZRLE, CopyRect, Hextile, RRE, Raw, and the screen changing size
std::string RfbUpdateRequest(bool incremental, int x, int y, int width, int height);
std::string RfbKeyEvent(bool down, uint32_t keysym);
std::string RfbPointerEvent(int buttons, int x, int y);  // buttons: 1 left, 2 middle, 4 right, 8 wheel up, 16 down
std::string RfbClientCutText(const std::string& latin1);

// The X keysym for a Windows virtual key that has no character (Enter, arrows, F1, the left Shift...), 0 for others.
// `extended` is the key's extended flag (the Enter of the number pad, the right Ctrl and Alt).
uint32_t KeysymForVirtualKey(unsigned vk, bool extended);
// The X keysym for a character typed.
uint32_t KeysymForChar(char32_t c);

// The clipboard as the protocol has it (Latin-1, lines ending in \n) and as Windows has it.
std::string Utf16ToRfbText(const std::wstring& text);
std::wstring RfbTextToUtf16(const std::string& latin1);

}  // namespace tn
