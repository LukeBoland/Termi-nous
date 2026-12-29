#include "FileTransfer.h"
#include "ErrorLog.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>

namespace tn::xfer {

namespace {

constexpr char SOH = 0x01, STX = 0x02, EOT = 0x04, ACK = 0x06, NAK = 0x15, CAN = 0x18, SUB = 0x1A;
constexpr uint64_t kBlockTimeoutMs = 10000;
constexpr int kMaxRetries = 10;

std::string SizeText(uint64_t bytes) {
    char buf[32];
    if (bytes < 1024) std::snprintf(buf, sizeof(buf), "%llu bytes", static_cast<unsigned long long>(bytes));
    else if (bytes < 1024 * 1024) std::snprintf(buf, sizeof(buf), "%.1f KB", static_cast<double>(bytes) / 1024.0);
    else std::snprintf(buf, sizeof(buf), "%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    return buf;
}

std::string FilesText(int files, uint64_t bytes) {
    return std::to_string(files) + (files == 1 ? " file" : " files") + " (" + SizeText(bytes) + ")";
}

std::string NameOf(const std::filesystem::path& p) {
    const std::u8string u = p.filename().u8string();
    return std::string(u.begin(), u.end());
}

// A name that isn't valid UTF-8 (a peer's to choose) would make the conversion throw: its non-ASCII bytes become _.
std::filesystem::path PathOf(const std::string& utf8) {
    try {
        return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
    } catch (const std::exception&) {
        std::string ascii = utf8;
        for (char& c : ascii)
            if (static_cast<unsigned char>(c) >= 0x80) c = '_';
        return std::filesystem::path(ascii);
    }
}

uint64_t FileSize(const std::filesystem::path& p) {
    std::error_code ec;
    const auto size = std::filesystem::file_size(p, ec);
    return ec ? 0 : static_cast<uint64_t>(size);
}

// --- XMODEM and YMODEM

class XYSender : public Transfer {
public:
    XYSender(Protocol p, std::vector<std::filesystem::path> files) : proto_(p), files_(std::move(files)) {
        // XMODEM sends one file.
        if (proto_ != Protocol::YModem && files_.size() > 1) files_.resize(1);
    }

    void Start(uint64_t now) override {
        started_ = last_ = now;
        status_.message = "Waiting for the other side to start receiving";
        if (files_.empty()) return Finish(false, "No file was chosen.");
        if (proto_ != Protocol::YModem && !Open(0)) return;
    }

    void Received(const char* data, size_t size, uint64_t now) override {
        for (size_t i = 0; i < size && !status_.finished; ++i) {
            const char c = data[i];
            if (c == CAN) {
                if (++cans_ >= 2) Finish(false, "The other side cancelled.");
                continue;
            }
            cans_ = 0;
            On(c, now);
        }
    }

    void Tick(uint64_t now) override {
        if (status_.finished) return;
        if (state_ == State::WaitStart || state_ == State::WaitNext) {
            if (now - last_ > 60000) Finish(false, "The other side didn't start receiving.");
            return;
        }
        if (now - last_ > kBlockTimeoutMs) Resend(now);
    }

private:
    enum class State { WaitStart, Header, WaitData, Block, Eot, WaitNext, End };

    size_t BlockSize() const { return proto_ == Protocol::XModem ? 128 : 1024; }

    bool Open(size_t index) {
        in_.close();
        in_.clear();
        in_.open(files_[index], std::ios::binary);
        if (!in_) {
            Finish(false, "Couldn't open " + NameOf(files_[index]) + ".");
            return false;
        }
        size_ = FileSize(files_[index]);
        sent_ = 0;
        status_.file = NameOf(files_[index]);
        status_.total = size_;
        status_.done = 0;
        return true;
    }

    void Packet(uint8_t number, std::string data, size_t length, char pad = SUB) {
        data.resize(length, pad);
        block_.clear();
        block_ += length == 128 ? SOH : STX;
        block_ += static_cast<char>(number);
        block_ += static_cast<char>(255 - number);
        block_ += data;
        if (crc_) {
            const uint16_t crc = Crc16(data.data(), data.size());
            block_ += static_cast<char>(crc >> 8);
            block_ += static_cast<char>(crc & 0xFF);
        } else {
            uint8_t sum = 0;
            for (char b : data) sum = static_cast<uint8_t>(sum + static_cast<uint8_t>(b));
            block_ += static_cast<char>(sum);
        }
        out_ += block_;
        retries_ = 0;
    }

    // YMODEM's block 0: the name and size, or empty to end the batch.
    void Header(uint64_t now, bool end) {
        std::string info;
        if (!end) {
            info = NameOf(files_[index_]);
            info += '\0';
            info += std::to_string(size_);
        }
        Packet(0, info, info.size() < 128 ? 128 : 1024, '\0');  // block 0 is padded with NULs
        last_ = now;
    }

    // The next block of the file, or EOT when it has all gone.
    void NextBlock(uint64_t now) {
        std::string data(BlockSize(), '\0');
        in_.read(data.data(), static_cast<std::streamsize>(data.size()));
        const size_t n = static_cast<size_t>(in_.gcount());
        last_ = now;
        if (n == 0) {
            block_ = std::string(1, EOT);
            out_ += block_;
            retries_ = 0;
            state_ = State::Eot;
            return;
        }
        data.resize(n);
        sent_ += n;
        Packet(number_, data, n <= 128 ? 128 : BlockSize());
        state_ = State::Block;
    }

    void Resend(uint64_t now) {
        if (++retries_ > kMaxRetries) return Finish(false, "The other side stopped answering.");
        out_ += block_;
        last_ = now;
    }

    void On(char c, uint64_t now) {
        switch (state_) {
            case State::WaitStart:
                if (c != 'C' && c != NAK) return;
                crc_ = c == 'C';
                number_ = 1;
                if (proto_ == Protocol::YModem) {
                    if (!Open(index_)) return;
                    Header(now, false);
                    state_ = State::Header;
                } else {
                    NextBlock(now);
                }
                status_.message.clear();
                return;
            case State::Header:
                if (c == ACK) state_ = State::WaitData;
                else if (c == NAK) Resend(now);
                return;
            case State::WaitData:
                if (c != 'C' && c != NAK) return;
                number_ = 1;
                NextBlock(now);
                return;
            case State::Block:
                if (c == ACK) {
                    ++number_;
                    status_.done = sent_;
                    NextBlock(now);
                } else if (c == NAK) {
                    Resend(now);
                }
                return;
            case State::Eot:
                if (c == NAK) {
                    Resend(now);  // YMODEM asks for EOT twice
                } else if (c == ACK) {
                    ++status_.files;
                    total_ += size_;
                    status_.done = size_;
                    if (proto_ != Protocol::YModem)
                        return Finish(true, "Sent " + status_.file + " (" + SizeText(size_) + ").");
                    ++index_;
                    state_ = State::WaitNext;
                    last_ = now;
                }
                return;
            case State::WaitNext:
                if (c != 'C' && c != NAK) return;
                if (index_ < files_.size()) {
                    if (!Open(index_)) return;
                    Header(now, false);
                    state_ = State::Header;
                } else {
                    Header(now, true);
                    state_ = State::End;
                }
                return;
            case State::End:
                if (c == ACK) Finish(true, "Sent " + FilesText(status_.files, total_) + ".");
                else if (c == NAK) Resend(now);
                return;
        }
    }

    Protocol proto_;
    std::vector<std::filesystem::path> files_;
    size_t index_ = 0;
    std::ifstream in_;
    uint64_t size_ = 0, sent_ = 0, total_ = 0, started_ = 0, last_ = 0;
    State state_ = State::WaitStart;
    bool crc_ = true;
    uint8_t number_ = 1;
    std::string block_;
    int retries_ = 0, cans_ = 0;
};

class XYReceiver : public Transfer {
public:
    XYReceiver(Protocol p, ReceiveOptions options) : proto_(p), options_(std::move(options)) {}

    void Start(uint64_t now) override {
        expectHeader_ = proto_ == Protocol::YModem;
        expect_ = expectHeader_ ? 0 : 1;
        status_.message = "Waiting for the other side to send";
        Poke(now);
    }

    void Received(const char* data, size_t size, uint64_t now) override {
        for (size_t i = 0; i < size && !status_.finished; ++i) {
            const char c = data[i];
            last_ = now;
            if (packet_.empty()) {
                if (c == SOH || c == STX) {
                    need_ = 3 + (c == SOH ? 128 : 1024) + (crc_ ? 2 : 1);
                    packet_ += c;
                    starting_ = false;
                    status_.message.clear();
                } else if (c == EOT) {
                    OnEot();
                } else if (c == CAN) {
                    if (++cans_ >= 2) Finish(false, "The other side cancelled.");
                    continue;
                }
                cans_ = 0;
                continue;
            }
            packet_ += c;
            if (packet_.size() == need_) {
                OnPacket();
                packet_.clear();
            }
        }
    }

    void Tick(uint64_t now) override {
        if (status_.finished) return;
        if (starting_) {
            if (now - last_ < 3000) return;
            ++pokes_;
            if (proto_ != Protocol::YModem && pokes_ == 4) crc_ = false;  // a sender that only does checksums
            if (pokes_ > 10) return Finish(false, "Nothing was sent.");
            Poke(now);
            return;
        }
        if (now - last_ > kBlockTimeoutMs) {
            packet_.clear();
            if (++errors_ > kMaxRetries) return Finish(false, "The other side stopped sending.");
            out_ += NAK;
            last_ = now;
        }
    }

private:
    void Poke(uint64_t now) {
        out_ += crc_ ? 'C' : NAK;
        last_ = now;
    }

    bool OpenFile(const std::string& name, uint64_t size, bool replace = false) {
        path_ = replace ? options_.folder / PathOf(SafeFileName(name)) : FreePath(options_.folder, SafeFileName(name));
        file_.open(path_, std::ios::binary | std::ios::trunc);
        if (!file_) {
            Cancel("Couldn't create " + NameOf(path_) + ".");
            return false;
        }
        size_ = size;
        got_ = 0;
        status_.file = NameOf(path_);
        status_.total = size;
        status_.done = 0;
        return true;
    }

    void Write(const std::string& data) {
        size_t n = data.size();
        if (size_ && got_ + n > size_) n = static_cast<size_t>(size_ - got_);  // YMODEM pads the last block
        file_.write(data.data(), static_cast<std::streamsize>(n));
        if (!file_) return Cancel("Couldn't write " + NameOf(path_) + ": the disk may be full.");
        got_ += n;
        status_.done = got_;
    }

    void CloseFile() {
        file_.close();
        written_.push_back(path_);
        ++status_.files;
        total_ += got_;
    }

    void OnPacket() {
        const size_t length = packet_[0] == SOH ? 128 : 1024;
        const uint8_t number = static_cast<uint8_t>(packet_[1]), inverse = static_cast<uint8_t>(packet_[2]);
        const std::string data = packet_.substr(3, length);
        bool good = static_cast<uint8_t>(number + inverse) == 255;
        if (crc_) {
            const uint16_t crc = Crc16(data.data(), data.size());
            good = good && static_cast<uint8_t>(packet_[3 + length]) == (crc >> 8) &&
                   static_cast<uint8_t>(packet_[4 + length]) == (crc & 0xFF);
        } else {
            uint8_t sum = 0;
            for (char b : data) sum = static_cast<uint8_t>(sum + static_cast<uint8_t>(b));
            good = good && static_cast<uint8_t>(packet_[3 + length]) == sum;
        }
        if (!good) {
            if (++errors_ > kMaxRetries) return Cancel("Too many damaged blocks.");
            out_ += NAK;
            return;
        }
        errors_ = 0;
        if (expectHeader_) {
            if (number != 0) {
                out_ += ACK;  // a repeat of the last block, whose ACK went missing
                return;
            }
            const std::string name = data.substr(0, data.find('\0'));
            if (name.empty()) {
                out_ += ACK;
                return Finish(true, "Received " + FilesText(status_.files, total_) + ".");
            }
            const size_t sizeAt = data.find('\0') + 1;
            const uint64_t size = std::strtoull(data.c_str() + sizeAt, nullptr, 10);
            if (!OpenFile(name, size)) return;
            expectHeader_ = false;
            expect_ = 1;
            out_ += ACK;
            out_ += 'C';
            return;
        }
        if (number == expect_) {
            if (!file_.is_open() && !OpenFile(options_.xmodemName, 0, options_.replaceXmodem)) return;
            if (proto_ == Protocol::YModem) {
                Write(data);
            } else {
                // XMODEM pads the last block with SUB, and says nothing of the size: hold each block back until the
                // next comes, so the padding can come off the last.
                if (!pending_.empty()) Write(pending_);
                pending_ = data;
            }
            ++expect_;
            out_ += ACK;
        } else if (number == static_cast<uint8_t>(expect_ - 1)) {
            out_ += ACK;
        } else {
            Cancel("Blocks came out of order.");
        }
    }

    void OnEot() {
        if (proto_ != Protocol::YModem) {
            out_ += ACK;
            while (!pending_.empty() && pending_.back() == SUB) pending_.pop_back();
            if (!file_.is_open() && !OpenFile(options_.xmodemName, 0, options_.replaceXmodem)) return;
            Write(pending_);
            pending_.clear();
            CloseFile();
            return Finish(true, "Received " + status_.file + " (" + SizeText(got_) + ").");
        }
        if (expectHeader_) return;
        if (++eots_ == 1) {
            out_ += NAK;  // YMODEM makes sure of EOT by asking for it again
            return;
        }
        eots_ = 0;
        out_ += ACK;
        CloseFile();
        expectHeader_ = true;
        expect_ = 0;
        out_ += 'C';
    }

    Protocol proto_;
    ReceiveOptions options_;
    std::string packet_, pending_;
    size_t need_ = 0;
    bool crc_ = true, starting_ = true, expectHeader_ = false;
    uint8_t expect_ = 1;
    int pokes_ = 0, errors_ = 0, cans_ = 0, eots_ = 0;
    uint64_t last_ = 0, size_ = 0, got_ = 0, total_ = 0;
    std::ofstream file_;
    std::filesystem::path path_;
};

// --- ZMODEM

constexpr uint8_t ZPAD = '*', ZDLE = 0x18, ZBIN = 'A', ZHEX = 'B', ZBIN32 = 'C';
enum : uint8_t {
    ZRQINIT = 0, ZRINIT, ZSINIT, ZACK, ZFILE, ZSKIP, ZNAK, ZABORT, ZFIN, ZRPOS, ZDATA, ZEOF, ZFERR, ZCRC, ZCHALLENGE,
    ZCOMPL, ZCAN, ZFREECNT, ZCOMMAND
};
constexpr uint8_t ZCRCE = 'h', ZCRCG = 'i', ZCRCQ = 'j', ZCRCW = 'k', ZRUB0 = 'l', ZRUB1 = 'm';
constexpr uint8_t CANFDX = 0x01, CANOVIO = 0x02, CANFC32 = 0x20;

void Escaped(std::string& out, uint8_t c) {
    switch (c) {
        case ZDLE: case 0x10: case 0x11: case 0x13: case 0x90: case 0x91: case 0x93: case 0x0D: case 0x8D:
            out += static_cast<char>(ZDLE);
            out += static_cast<char>(c ^ 0x40);
            return;
        case 0x7F: out += static_cast<char>(ZDLE); out += static_cast<char>(ZRUB0); return;
        case 0xFF: out += static_cast<char>(ZDLE); out += static_cast<char>(ZRUB1); return;  // telnet's IAC
        default: out += static_cast<char>(c);
    }
}

void Position(uint64_t pos, uint8_t p[4]) {
    for (int i = 0; i < 4; ++i) p[i] = static_cast<uint8_t>(pos >> (8 * i));
}
uint64_t Position(const uint8_t p[4]) {
    return static_cast<uint64_t>(p[0]) | (static_cast<uint64_t>(p[1]) << 8) | (static_cast<uint64_t>(p[2]) << 16) |
           (static_cast<uint64_t>(p[3]) << 24);
}

std::string HexHeader(uint8_t type, const uint8_t p[4]) {
    static const char digits[] = "0123456789abcdef";
    const uint8_t bytes[5] = {type, p[0], p[1], p[2], p[3]};
    const uint16_t crc = Crc16(bytes, 5);
    std::string s = "**";
    s += static_cast<char>(ZDLE);
    s += static_cast<char>(ZHEX);
    auto hex = [&](uint8_t b) {
        s += digits[b >> 4];
        s += digits[b & 15];
    };
    for (uint8_t b : bytes) hex(b);
    hex(static_cast<uint8_t>(crc >> 8));
    hex(static_cast<uint8_t>(crc & 0xFF));
    s += "\r\x8a";
    if (type != ZFIN && type != ZACK) s += '\x11';
    return s;
}

std::string HexHeader(uint8_t type, uint64_t pos = 0) {
    uint8_t p[4];
    Position(pos, p);
    return HexHeader(type, p);
}

std::string BinHeader(uint8_t type, const uint8_t p[4], bool crc32) {
    std::string s = "*";
    s += static_cast<char>(ZDLE);
    s += static_cast<char>(crc32 ? ZBIN32 : ZBIN);
    const uint8_t bytes[5] = {type, p[0], p[1], p[2], p[3]};
    for (uint8_t b : bytes) Escaped(s, b);
    if (crc32) {
        const uint32_t crc = Crc32(bytes, 5);
        for (int i = 0; i < 4; ++i) Escaped(s, static_cast<uint8_t>(crc >> (8 * i)));
    } else {
        const uint16_t crc = Crc16(bytes, 5);
        Escaped(s, static_cast<uint8_t>(crc >> 8));
        Escaped(s, static_cast<uint8_t>(crc & 0xFF));
    }
    return s;
}

std::string BinHeader(uint8_t type, uint64_t pos, bool crc32) {
    uint8_t p[4];
    Position(pos, p);
    return BinHeader(type, p, crc32);
}

std::string Subpacket(const std::string& data, uint8_t end, bool crc32) {
    std::string s;
    s.reserve(data.size() + data.size() / 8 + 8);
    for (char c : data) Escaped(s, static_cast<uint8_t>(c));
    s += static_cast<char>(ZDLE);
    s += static_cast<char>(end);
    if (crc32) {
        uint32_t crc = Crc32(data.data(), data.size());
        crc = Crc32(&end, 1, crc);
        for (int i = 0; i < 4; ++i) Escaped(s, static_cast<uint8_t>(crc >> (8 * i)));
    } else {
        uint16_t crc = Crc16(data.data(), data.size());
        crc = Crc16(&end, 1, crc);
        Escaped(s, static_cast<uint8_t>(crc >> 8));
        Escaped(s, static_cast<uint8_t>(crc & 0xFF));
    }
    return s;
}

struct ZEvent {
    enum Kind { Header, Data, Cancelled } kind = Header;
    bool ok = false;
    uint8_t type = 0, p[4] = {};
    std::string data;
    uint8_t end = 0;
};

// What arrives, a byte at a time: headers (hex or binary), the data subpackets after them, and cancelling.
class ZReader {
public:
    bool wantData = false;

    bool Feed(uint8_t c, ZEvent& ev) {
        if (c == CAN) {
            if (++cans_ >= 5) {
                cans_ = 0;
                state_ = State::Seek;
                wantData = false;
                ev = ZEvent();
                ev.kind = ZEvent::Cancelled;
                return true;
            }
        } else {
            cans_ = 0;
        }
        if (c == 0x11 || c == 0x13 || c == 0x91 || c == 0x93) return false;  // flow control, never data
        if (wantData && state_ == State::Seek) {
            state_ = State::Data;
            buf_.clear();
            escape_ = false;
        }
        switch (state_) {
            case State::Seek:
                if (c == ZPAD) state_ = State::Pad;
                return false;
            case State::Pad:
                if (c == ZPAD) return false;
                state_ = c == ZDLE ? State::Format : State::Seek;
                return false;
            case State::Format:
                buf_.clear();
                escape_ = false;
                hex_ = digits_ = 0;
                if (c == ZHEX) state_ = State::Hex;
                else if (c == ZBIN || c == ZBIN32) {
                    crc32_ = c == ZBIN32;
                    state_ = State::Bin;
                } else {
                    state_ = State::Seek;
                }
                return false;
            case State::Hex: {
                const int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
                if (v < 0) {
                    state_ = State::Seek;
                    return false;
                }
                hex_ = hex_ * 16 + v;
                if (++digits_ % 2 == 0) {
                    buf_ += static_cast<char>(hex_);
                    hex_ = 0;
                }
                if (buf_.size() < 7) return false;
                digits_ = 0;
                state_ = State::Seek;
                crc32_ = false;
                const uint16_t crc = Crc16(buf_.data(), 5);
                return Emit(ev, (static_cast<uint8_t>(buf_[5]) << 8 | static_cast<uint8_t>(buf_[6])) == crc);
            }
            case State::Bin: {
                int b = Unescape(c);
                if (b < 0) return false;
                if (b > 0xFF) {
                    state_ = State::Seek;
                    return false;
                }
                buf_ += static_cast<char>(b);
                if (buf_.size() < (crc32_ ? 9u : 7u)) return false;
                state_ = State::Seek;
                if (crc32_) {
                    const uint32_t crc = Crc32(buf_.data(), 5);
                    uint32_t got = 0;
                    for (int i = 0; i < 4; ++i) got |= static_cast<uint32_t>(static_cast<uint8_t>(buf_[5 + i])) << (8 * i);
                    return Emit(ev, got == crc);
                }
                const uint16_t crc = Crc16(buf_.data(), 5);
                return Emit(ev, (static_cast<uint8_t>(buf_[5]) << 8 | static_cast<uint8_t>(buf_[6])) == crc);
            }
            case State::Data: {
                const int b = Unescape(c);
                if (b < 0) return false;
                if (b >= 0x100) {
                    const uint8_t marker = static_cast<uint8_t>(b - 0x100);
                    if (marker < ZCRCE || marker > ZCRCW) return Bad(ev);
                    end_ = marker;
                    crcBuf_.clear();
                    state_ = State::DataCrc;
                    return false;
                }
                buf_ += static_cast<char>(b);
                if (buf_.size() > 8192) return Bad(ev);
                return false;
            }
            case State::DataCrc: {
                const int b = Unescape(c);
                if (b < 0) return false;
                if (b > 0xFF) return Bad(ev);
                crcBuf_ += static_cast<char>(b);
                if (crcBuf_.size() < (dataCrc32_ ? 4u : 2u)) return false;
                bool good;
                if (dataCrc32_) {
                    uint32_t crc = Crc32(buf_.data(), buf_.size());
                    crc = Crc32(&end_, 1, crc);
                    uint32_t got = 0;
                    for (int i = 0; i < 4; ++i) got |= static_cast<uint32_t>(static_cast<uint8_t>(crcBuf_[i])) << (8 * i);
                    good = got == crc;
                } else {
                    uint16_t crc = Crc16(buf_.data(), buf_.size());
                    crc = Crc16(&end_, 1, crc);
                    good = (static_cast<uint8_t>(crcBuf_[0]) << 8 | static_cast<uint8_t>(crcBuf_[1])) == crc;
                }
                ev = ZEvent();
                ev.kind = ZEvent::Data;
                ev.ok = good;
                ev.data.swap(buf_);
                ev.end = end_;
                buf_.clear();
                // More of the frame follows ZCRCG and ZCRCQ; a header follows the others.
                if (!good || end_ == ZCRCE || end_ == ZCRCW) {
                    wantData = false;
                    state_ = State::Seek;
                } else {
                    state_ = State::Data;
                }
                return true;
            }
        }
        return false;
    }

    void StopData() {
        wantData = false;
        state_ = State::Seek;
    }

private:
    enum class State { Seek, Pad, Format, Hex, Bin, Data, DataCrc };

    // The byte meant, -1 while it's a ZDLE, or 0x100 + a frame end marker.
    int Unescape(uint8_t c) {
        if (escape_) {
            escape_ = false;
            if (c >= ZCRCE && c <= ZCRCW) return 0x100 + c;
            if (c == ZRUB0) return 0x7F;
            if (c == ZRUB1) return 0xFF;
            if ((c & 0x60) == 0x40) return c ^ 0x40;
            return 0x200;  // not a valid escape
        }
        if (c == ZDLE) {
            escape_ = true;
            return -1;
        }
        return c;
    }

    bool Emit(ZEvent& ev, bool ok) {
        ev = ZEvent();
        ev.kind = ZEvent::Header;
        ev.ok = ok;
        ev.type = static_cast<uint8_t>(buf_[0]);
        for (int i = 0; i < 4; ++i) ev.p[i] = static_cast<uint8_t>(buf_[1 + i]);
        dataCrc32_ = crc32_;
        if (ok && (ev.type == ZFILE || ev.type == ZDATA || ev.type == ZSINIT || ev.type == ZCOMMAND)) wantData = true;
        return true;
    }

    bool Bad(ZEvent& ev) {
        ev = ZEvent();
        ev.kind = ZEvent::Data;
        ev.ok = false;
        buf_.clear();
        StopData();
        return true;
    }

    State state_ = State::Seek;
    std::string buf_, crcBuf_;
    bool escape_ = false, crc32_ = false, dataCrc32_ = false;
    int hex_ = 0, digits_ = 0, cans_ = 0;
    uint8_t end_ = 0;
};

class ZReceiver : public Transfer {
public:
    explicit ZReceiver(ReceiveOptions options) : options_(std::move(options)) {}
    std::string_view Trailer() const override { return status_.ok ? "OO" : ""; }

    void Start(uint64_t now) override {
        status_.message = "Waiting for the other side to send";
        SendInit(now);
    }

    void Received(const char* data, size_t size, uint64_t now) override {
        ZEvent ev;
        for (size_t i = 0; i < size && !status_.finished; ++i) {
            if (!reader_.Feed(static_cast<uint8_t>(data[i]), ev)) continue;
            last_ = now;
            timeouts_ = 0;
            if (ev.kind == ZEvent::Cancelled) Finish(false, "The other side cancelled.");
            else if (ev.kind == ZEvent::Header) OnHeader(ev, now);
            else OnData(ev, now);
        }
    }

    void Tick(uint64_t now) override {
        if (status_.finished || now - last_ < (file_.is_open() ? kBlockTimeoutMs : 5000)) return;
        if (++timeouts_ > 6) return Finish(false, file_.is_open() ? "The other side stopped sending." : "Nothing was sent.");
        if (file_.is_open()) Send(HexHeader(ZRPOS, pos_), now);
        else Send(last_header_, now);
    }

private:
    void Send(const std::string& h, uint64_t now) {
        last_header_ = h;
        out_ += h;
        last_ = now;
    }

    void SendInit(uint64_t now) {
        uint8_t p[4] = {0, 0, 0, static_cast<uint8_t>(CANFDX | CANOVIO | (options_.crc32 ? CANFC32 : 0))};
        Send(HexHeader(ZRINIT, p), now);
    }

    void OnHeader(const ZEvent& ev, uint64_t now) {
        if (!ev.ok) return Send(HexHeader(ZNAK), now);
        type_ = ev.type;
        const uint64_t pos = Position(ev.p);
        switch (ev.type) {
            case ZRQINIT: return SendInit(now);
            case ZFILE: case ZSINIT: return;  // their data follows
            case ZDATA:
                if (!file_.is_open()) {
                    reader_.StopData();
                    return Send(HexHeader(ZSKIP), now);
                }
                if (pos != pos_) {
                    reader_.StopData();
                    return Send(HexHeader(ZRPOS, pos_), now);
                }
                return;
            case ZEOF:
                if (!file_.is_open()) return;
                if (pos != pos_) {
                    // It ended further on than what arrived: ask for the rest again.
                    if (pos > pos_) Send(HexHeader(ZRPOS, pos_), now);
                    return;
                }
                file_.close();
                if (!file_) return CouldNotWrite();
                written_.push_back(path_);
                ++status_.files;
                total_ += pos_;
                return SendInit(now);
            case ZFIN:
                out_ += HexHeader(ZFIN);
                return Finish(true, "Received " + FilesText(status_.files, total_) + ".");
            case ZNAK: return Send(last_header_, now);
            case ZCOMMAND: return Cancel("The other side asked to run a command, which isn't allowed.");
            case ZCAN: case ZABORT: case ZFERR: return Finish(false, "The other side cancelled.");
            default: return;
        }
    }

    void OnData(const ZEvent& ev, uint64_t now) {
        if (!ev.ok) {
            if (type_ == ZDATA && file_.is_open()) return Send(HexHeader(ZRPOS, pos_), now);
            return Send(HexHeader(ZNAK), now);
        }
        if (type_ == ZSINIT) return Send(HexHeader(ZACK), now);
        if (type_ == ZFILE) {
            // "name\0size mtime mode serial filesleft bytesleft\0"
            const std::string name = ev.data.substr(0, ev.data.find('\0'));
            const size_t infoAt = ev.data.find('\0');
            const uint64_t size = infoAt == std::string::npos ? 0 : std::strtoull(ev.data.c_str() + infoAt + 1, nullptr, 10);
            if (file_.is_open()) {
                // The same file again (its ZRPOS crossed a repeated ZFILE): carry on from where it is.
                if (name == name_) return Send(HexHeader(ZRPOS, pos_), now);
                file_.close();  // another: what came of this one stays as it is
            }
            if (++offered_ > kMostFiles) return Cancel("The other side sent more than " + std::to_string(kMostFiles) + " files.");
            if (!Room(size)) return Cancel("There isn't room on the disk for " + SafeFileName(name) + ".");
            name_ = name;
            path_ = FreePath(options_.folder, SafeFileName(name));
            file_.open(path_, std::ios::binary | std::ios::trunc);
            if (!file_) return Send(HexHeader(ZSKIP), now);
            pos_ = 0;
            status_.file = NameOf(path_);
            status_.total = size;
            status_.done = 0;
            status_.message.clear();
            return Send(HexHeader(ZRPOS, uint64_t{0}), now);
        }
        if (type_ != ZDATA || !file_.is_open()) return;
        file_.write(ev.data.data(), static_cast<std::streamsize>(ev.data.size()));
        if (!file_) return CouldNotWrite();
        if (pos_ / kCheckRoomEvery != (pos_ + ev.data.size()) / kCheckRoomEvery && !Room(0))
            return Cancel("The disk is nearly full, so " + NameOf(path_) + " isn't complete.");
        pos_ += ev.data.size();
        status_.done = pos_;
        if (ev.end == ZCRCQ || ev.end == ZCRCW) Send(HexHeader(ZACK, pos_), now);
    }

    // The sender chooses the size and the number of files, and receiving can start by itself: it mustn't fill the disk.
    static constexpr int kMostFiles = 1000;
    static constexpr uint64_t kLeaveFree = 256ull << 20, kCheckRoomEvery = 16ull << 20;
    bool Room(uint64_t size) const {
        std::error_code ec;
        const auto space = std::filesystem::space(options_.folder, ec);
        return ec || (space.available > kLeaveFree && space.available - kLeaveFree >= size);
    }
    void CouldNotWrite() { Cancel("Couldn't write " + NameOf(path_) + ": the disk may be full."); }

    int offered_ = 0;
    ReceiveOptions options_;
    ZReader reader_;
    std::ofstream file_;
    std::filesystem::path path_;
    std::string last_header_, name_;
    uint8_t type_ = 0;
    uint64_t pos_ = 0, total_ = 0, last_ = 0;
    int timeouts_ = 0;
};

class ZSender : public Transfer {
public:
    explicit ZSender(std::vector<std::filesystem::path> files) : files_(std::move(files)) {}

    void Start(uint64_t now) override {
        if (files_.empty()) return Finish(false, "No file was chosen.");
        status_.message = "Waiting for the other side to start receiving";
        out_ += "rz\r";
        Send(HexHeader(ZRQINIT), now);
    }

    void Received(const char* data, size_t size, uint64_t now) override {
        ZEvent ev;
        for (size_t i = 0; i < size && !status_.finished; ++i) {
            if (!reader_.Feed(static_cast<uint8_t>(data[i]), ev)) continue;
            last_ = now;
            timeouts_ = 0;
            if (ev.kind == ZEvent::Cancelled) Finish(false, "The other side cancelled.");
            else if (ev.kind == ZEvent::Header && ev.ok) OnHeader(ev, now);
        }
        Pump();
    }

    void Tick(uint64_t now) override {
        if (status_.finished) return;
        if (state_ == State::Sending) {
            Pump();
            last_ = now;
            return;
        }
        if (now - last_ < kBlockTimeoutMs) return;
        if (++timeouts_ > 6) return Finish(false, "The other side stopped answering.");
        Send(last_header_, now);
    }

private:
    enum class State { WaitInit, WaitPos, Sending, WaitEof, WaitFin };

    void Send(const std::string& h, uint64_t now) {
        last_header_ = h;
        out_ += h;
        last_ = now;
    }

    void NextFile(uint64_t now) {
        in_.close();
        in_.clear();
        if (index_ >= files_.size()) {
            state_ = State::WaitFin;
            return Send(HexHeader(ZFIN), now);
        }
        const auto& path = files_[index_++];
        in_.open(path, std::ios::binary);
        if (!in_) return Finish(false, "Couldn't open " + NameOf(path) + ".");
        size_ = FileSize(path);
        pos_ = 0;
        status_.file = NameOf(path);
        status_.total = size_;
        status_.done = 0;
        status_.message.clear();
        uint64_t left = 0;
        for (size_t i = index_; i < files_.size(); ++i) left += FileSize(files_[i]);
        std::string info = status_.file;
        info += '\0';
        info += std::to_string(size_) + " 0 0 0 " + std::to_string(files_.size() - index_ + 1) + " " + std::to_string(left + size_);
        info += '\0';
        const uint8_t flags[4] = {0, 0, 0, 0};
        state_ = State::WaitPos;
        Send(BinHeader(ZFILE, flags, crc32_) + Subpacket(info, ZCRCW, crc32_), now);
    }

    void OnHeader(const ZEvent& ev, uint64_t now) {
        const uint64_t pos = Position(ev.p);
        switch (ev.type) {
            case ZRINIT:
                if (state_ == State::WaitInit) {
                    crc32_ = (ev.p[3] & CANFC32) != 0;
                    return NextFile(now);
                }
                if (state_ == State::WaitEof) {
                    ++status_.files;
                    total_ += size_;
                    return NextFile(now);
                }
                if (state_ == State::WaitPos) return Send(last_header_, now);
                return;
            case ZRPOS:
                if (state_ != State::WaitPos && state_ != State::Sending && state_ != State::WaitEof) return;
                in_.clear();
                in_.seekg(static_cast<std::streamoff>(std::min(pos, size_)));
                pos_ = std::min(pos, size_);
                state_ = State::Sending;
                // Whatever was waiting to go is from before the error: start again from where it asks.
                out_.clear();
                Send(BinHeader(ZDATA, pos_, crc32_), now);
                return;
            case ZSKIP:
                if (state_ == State::WaitPos || state_ == State::Sending || state_ == State::WaitEof) {
                    out_.clear();
                    return NextFile(now);
                }
                return;
            case ZNAK: return Send(last_header_, now);
            case ZFIN:
                if (state_ != State::WaitFin) return;
                out_ += "OO";
                return Finish(true, "Sent " + FilesText(status_.files, total_) + ".");
            case ZCAN: case ZABORT: case ZFERR: return Finish(false, "The other side cancelled.");
            default: return;
        }
    }

    // Keeps the line busy while sending: subpackets of 1K, streamed (ZCRCG), the last ending the frame, then ZEOF.
    void Pump() {
        while (state_ == State::Sending && out_.size() < 32768) {
            std::string data(1024, '\0');
            in_.read(data.data(), static_cast<std::streamsize>(data.size()));
            data.resize(static_cast<size_t>(in_.gcount()));
            pos_ += data.size();
            const bool last = pos_ >= size_ || data.empty();
            out_ += Subpacket(data, last ? ZCRCE : ZCRCG, crc32_);
            status_.done = pos_;
            if (last) {
                state_ = State::WaitEof;
                last_header_ = BinHeader(ZEOF, pos_, crc32_);
                out_ += last_header_;
            }
        }
    }

    std::vector<std::filesystem::path> files_;
    size_t index_ = 0;
    ZReader reader_;
    std::ifstream in_;
    State state_ = State::WaitInit;
    bool crc32_ = false;
    std::string last_header_;
    uint64_t size_ = 0, pos_ = 0, total_ = 0, last_ = 0;
    int timeouts_ = 0;
};

uint64_t NowMs() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

}  // namespace

const char* ProtocolName(Protocol p) {
    switch (p) {
        case Protocol::XModem: return "XMODEM";
        case Protocol::XModem1K: return "XMODEM-1K";
        case Protocol::YModem: return "YMODEM";
        default: return "ZMODEM";
    }
}

void Transfer::Cancel(const std::string& why) {
    if (status_.finished) return;
    out_ += std::string(8, CAN);
    out_ += std::string(8, '\b');
    Finish(false, why);
}

void Transfer::Finish(bool ok, const std::string& message) {
    if (status_.finished) return;
    status_.finished = true;
    status_.ok = ok;
    status_.message = message;
}

std::unique_ptr<Transfer> MakeSender(Protocol p, std::vector<std::filesystem::path> files) {
    if (p == Protocol::ZModem) return std::make_unique<ZSender>(std::move(files));
    return std::make_unique<XYSender>(p, std::move(files));
}

std::unique_ptr<Transfer> MakeReceiver(Protocol p, const ReceiveOptions& options) {
    if (p == Protocol::ZModem) return std::make_unique<ZReceiver>(options);
    return std::make_unique<XYReceiver>(p == Protocol::XModem1K ? Protocol::XModem : p, options);
}

bool LooksLikeZmodemSend(std::string_view data) { return data.find("**\x18" "B00") != std::string_view::npos; }
bool LooksLikeZmodemReceive(std::string_view data) { return data.find("**\x18" "B01") != std::string_view::npos; }

std::string SafeFileName(const std::string& name) {
    std::string s = name.substr(name.find_last_of("/\\") == std::string::npos ? 0 : name.find_last_of("/\\") + 1);
    std::string clean;
    for (char c : s) {
        if (static_cast<unsigned char>(c) < 0x20 || std::string_view("<>:\"|?*").find(c) != std::string_view::npos) continue;
        clean += c;
    }
    while (!clean.empty() && (clean.back() == '.' || clean.back() == ' ')) clean.pop_back();
    while (!clean.empty() && clean.front() == ' ') clean.erase(0, 1);
    if (clean.size() > 200) clean = clean.substr(0, 200);
    if (clean.empty()) return "received.bin";
    std::string stem = clean.substr(0, clean.find('.'));
    for (char& c : stem) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    static const char* const reserved[] = {"CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM3", "COM4", "COM5", "COM6",
                                           "COM7", "COM8", "COM9", "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6",
                                           "LPT7", "LPT8", "LPT9"};
    for (const char* r : reserved)
        if (stem == r) return "_" + clean;
    return clean;
}

std::filesystem::path FreePath(const std::filesystem::path& folder, const std::string& name) {
    std::error_code ec;
    const std::filesystem::path first = folder / PathOf(name);
    if (!std::filesystem::exists(first, ec)) return first;
    const std::filesystem::path p = PathOf(name);
    const auto stem = p.stem().u8string(), ext = p.extension().u8string();
    for (int n = 2;; ++n) {
        const std::u8string number = reinterpret_cast<const char8_t*>((" (" + std::to_string(n) + ")").c_str());
        const std::filesystem::path candidate = folder / std::filesystem::path(stem + number + ext);
        if (!std::filesystem::exists(candidate, ec)) return candidate;
    }
}

uint16_t Crc16(const void* data, size_t size, uint16_t crc) {
    const auto* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < size; ++i) {
        crc = static_cast<uint16_t>(crc ^ (p[i] << 8));
        for (int b = 0; b < 8; ++b) crc = static_cast<uint16_t>(crc & 0x8000 ? (crc << 1) ^ 0x1021 : crc << 1);
    }
    return crc;
}

uint32_t Crc32(const void* data, size_t size, uint32_t crc) {
    const auto* p = static_cast<const uint8_t*>(data);
    crc = ~crc;
    for (size_t i = 0; i < size; ++i) {
        crc ^= p[i];
        for (int b = 0; b < 8; ++b) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

std::string HexLines(const char* data, size_t size) {
    static const char digits[] = "0123456789ABCDEF";
    std::string out;
    for (size_t at = 0; at < size; at += 16) {
        const size_t n = std::min<size_t>(16, size - at);
        std::string text;
        for (size_t i = 0; i < 16; ++i) {
            if (i < n) {
                const uint8_t b = static_cast<uint8_t>(data[at + i]);
                out += digits[b >> 4];
                out += digits[b & 15];
                out += ' ';
                text += b >= 0x20 && b < 0x7F ? static_cast<char>(b) : '.';
            } else {
                out += "   ";
            }
        }
        out += ' ';
        out += text;
        out += "\r\n";
    }
    return out;
}

// --- Runner

Runner::Runner(std::function<void(const std::string&)> write, std::function<void(const std::string&)> show)
    : write_(std::move(write)), show_(std::move(show)) {}

Runner::~Runner() { Stop(); }

bool Runner::Busy() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return transfer_ != nullptr;
}

bool Runner::Start(std::unique_ptr<Transfer> transfer, const std::string& what) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (transfer_ || stopping_ || !transfer) return false;
    transfer_ = std::move(transfer);
    what_ = what;
    started_ = NowMs();
    lastShown_ = 0;
    lineOpen_ = false;
    transfer_->Start(started_);
    Flush(started_);
    if (!thread_.joinable()) thread_ = std::thread([this] { Loop(); });
    return true;
}

bool Runner::Incoming(const char* data, size_t size) {
    std::lock_guard<std::mutex> lock(mutex_);
    const uint64_t now = NowMs();
    if (!transfer_ && !trailer_.empty()) {
        // What ends the last transfer, if it comes soon after it.
        if (now > trailerUntil_) trailer_.clear();
        while (size > 0 && !trailer_.empty() && *data == trailer_.front()) {
            ++data;
            --size;
            trailer_.erase(0, 1);
        }
        if (size > 0) trailer_.clear();
        if (size == 0) return true;
    }
    if (!transfer_) {
        if (autoFolder_.empty() || stopping_ || !LooksLikeZmodemSend(std::string_view(data, size))) return false;
        ReceiveOptions options;
        options.folder = autoFolder_;
        transfer_ = MakeReceiver(Protocol::ZModem, options);
        what_ = "ZMODEM: receiving";
        started_ = now;
        lastShown_ = 0;
        lineOpen_ = false;
        transfer_->Start(now);
        if (!thread_.joinable()) thread_ = std::thread([this] { Loop(); });
    }
    transfer_->Received(data, size, now);
    Flush(now);
    return true;
}

void Runner::Cancel(const std::string& why) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!transfer_) return;
    transfer_->Cancel(why);
    Flush(NowMs());
}

void Runner::Stop() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
        transfer_.reset();
    }
    if (thread_.joinable()) thread_.join();
}

void Runner::Loop() {
    for (;;) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_) return;
        if (!transfer_) continue;
        const uint64_t now = NowMs();
        std::string why;
        if (!Guarded("Sending or receiving a file", [&] {
                transfer_->Tick(now);
                Flush(now);
            }, &why)) {
            transfer_.reset();
            if (show_) Guarded("Telling about a file transfer", [&] {
                show_("\r\n\x1b[31m[" + what_ + "] It stopped because of an unexpected error: " + why + "\x1b[0m\r\n");
                if (onFailure_) onFailure_(what_ + " stopped because of an unexpected error: " + why);
            });
        }
    }
}

void Runner::Flush(uint64_t now) {
    const std::string out = transfer_->TakeOutgoing();
    if (!out.empty() && write_) write_(out);
    const Status& s = transfer_->status();
    if (s.finished) {
        if (!s.ok) LogError(what_, s.message);
        if (!s.ok && onFailure_ && s.message.rfind("Cancelled", 0) != 0) onFailure_(what_ + " failed. " + s.message);
        if (show_)
            show_(std::string(lineOpen_ ? "\r\x1b[2K" : "\r\n") + "\x1b[" + (s.ok ? "32" : "31") + "m[" + what_ + "] " +
                  s.message + "\x1b[0m\r\n");
        trailer_ = std::string(transfer_->Trailer());
        trailerUntil_ = now + 3000;
        transfer_.reset();
        return;
    }
    if (now - lastShown_ < 250 || !show_) return;
    lastShown_ = now;
    std::string line = "[" + what_ + "] ";
    if (!s.message.empty()) {
        line += s.message + "...  Ctrl+C cancels.";
    } else {
        line += s.file + "  " + SizeText(s.done);
        if (s.total) line += " of " + SizeText(s.total) + " (" + std::to_string(s.done * 100 / s.total) + "%)";
        const uint64_t seconds = (now - started_) / 1000;
        if (seconds) line += "  " + SizeText(s.done / seconds) + "/s";
    }
    show_(std::string(lineOpen_ ? "\r\x1b[2K" : "\r\n") + "\x1b[36m" + line + "\x1b[0m");
    lineOpen_ = true;
}

}  // namespace tn::xfer
