#include "Terminal.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cwctype>
#include <iterator>

#include "Images.h"
#include "Utf.h"

namespace tn {

int CharWidth(char32_t cp) {
    if (cp == 0) return 0;
    if (cp < 0x20 || (cp >= 0x7F && cp < 0xA0)) return 0;
    // Combining marks (approximate).
    if ((cp >= 0x0300 && cp <= 0x036F) || (cp >= 0x200B && cp <= 0x200F) || (cp >= 0xFE00 && cp <= 0xFE0F) ||
        (cp >= 0x20D0 && cp <= 0x20FF))
        return 0;
    // Wide: CJK, Hangul, fullwidth forms, emoji.
    if ((cp >= 0x1100 && cp <= 0x115F) || (cp >= 0x2E80 && cp <= 0x303E) || (cp >= 0x3041 && cp <= 0x33FF) ||
        (cp >= 0x3400 && cp <= 0x4DBF) || (cp >= 0x4E00 && cp <= 0x9FFF) || (cp >= 0xA000 && cp <= 0xA4CF) ||
        (cp >= 0xAC00 && cp <= 0xD7A3) || (cp >= 0xF900 && cp <= 0xFAFF) || (cp >= 0xFE30 && cp <= 0xFE4F) ||
        (cp >= 0xFF00 && cp <= 0xFF60) || (cp >= 0xFFE0 && cp <= 0xFFE6) || (cp >= 0x1F300 && cp <= 0x1F64F) ||
        (cp >= 0x1F900 && cp <= 0x1F9FF) || (cp >= 0x20000 && cp <= 0x3FFFD))
        return 2;
    return 1;
}

namespace {
// DEC Special Graphics (line drawing) mapping for 0x60..0x7E.
char32_t DecGraphic(char32_t c) {
    static const char32_t map[] = {
        U'\u25C6', U'\u2592', U'\u2409', U'\u240C', U'\u240D', U'\u240A', U'\u00B0', U'\u00B1',  // `abcdefg
        U'\u2424', U'\u240B', U'\u2518', U'\u2510', U'\u250C', U'\u2514', U'\u253C', U'\u23BA',  // hijklmno
        U'\u23BB', U'\u2500', U'\u23BC', U'\u23BD', U'\u251C', U'\u2524', U'\u2534', U'\u252C',  // pqrstuvw
        U'\u2502', U'\u2264', U'\u2265', U'\u03C0', U'\u2260', U'\u00A3', U'\u00B7'};            // xyz{|}~
    if (c >= 0x60 && c <= 0x7E) return map[c - 0x60];
    return c;
}
}  // namespace

Terminal::Terminal(int cols, int rows, size_t maxScrollback)
    : cols_(std::max(1, cols)), rows_(std::max(1, rows)), maxScrollback_(maxScrollback) {
    Reset();
}

Cell Terminal::BlankCell() const {
    Cell c;
    c.bg = pen_.bg;  // erase uses current background (BCE)
    return c;
}

void Terminal::SetCellSize(float width, float height) {
    if (width > 0 && height > 0) {
        cellWidth_ = width;
        cellHeight_ = height;
    }
}

void Terminal::PruneImages() {
    const int64_t first = firstLine();
    images_.erase(std::remove_if(images_.begin(), images_.end(),
                                 [&](const ImagePlacement& p) { return p.line + p.rows <= first; }),
                  images_.end());
    // At most this much of them kept: the oldest go first.
    constexpr size_t kMaxBytes = 256u << 20;
    size_t bytes = 0;
    for (auto it = images_.rbegin(); it != images_.rend(); ++it) {
        bytes += it->image->Bytes();
        if (bytes > kMaxBytes && it != images_.rbegin()) {
            images_.erase(images_.begin(), it.base());
            break;
        }
    }
}

void Terminal::DropImagesAt(int64_t line, int col) {
    images_.erase(std::remove_if(images_.begin(), images_.end(),
                                 [&](const ImagePlacement& p) {
                                     return p.alt == usingAlt_ && line >= p.line && line < p.line + p.rows &&
                                            col >= p.col && col < p.col + p.cols;
                                 }),
                  images_.end());
}

static uint64_t NextImageId() {
    static uint64_t nextId = 1;
    return nextId++;
}

// The image goes at the cursor, over blank cells, and the cursor goes to the start of the line under it.
void Terminal::ShowImage(std::shared_ptr<InlineImage> image, float width, float height) {
    if (!image->id) image->id = NextImageId();  // a kept image shown again is the same one
    ImagePlacement p;
    p.image = image;
    p.width = width;
    p.height = height;
    p.cols = std::clamp(static_cast<int>(std::ceil(width / cellWidth_)), 1, cols_ - cx_);
    p.rows = std::max(1, static_cast<int>(std::ceil(height / cellHeight_)));
    p.col = cx_;
    p.alt = usingAlt_;
    pendingWrap_ = false;
    for (int r = 0; r < p.rows; ++r) {
        if (r == 0) p.line = AbsCursorLine();
        Line& l = screen_[static_cast<size_t>(cy_)];
        for (int c = p.col; c < p.col + p.cols && c < cols_; ++c) l.cells[static_cast<size_t>(c)] = BlankCell();
        LineFeed();
    }
    // Lines scrolled into the scrollback keep their numbers, so the image moves up with them.
    cx_ = 0;
    images_.push_back(std::move(p));
    PruneImages();
    Touch();
}

void Terminal::DcsDispatch() {
    if (!dcsBuffer_.empty() && dcsBuffer_[0] == '\x02') {
        if (dcsBuffer_.size() > 1 && dcsBuffer_[1] == 'G') KittyGraphics(dcsBuffer_.substr(2));
        std::string().swap(dcsBuffer_);  // a picture's, up to 32 MB
        return;
    }
    // Sixel: DCS P1 ; P2 ; P3 q data. P2 = 1 leaves what isn't drawn clear.
    const std::string& d = dcsBuffer_;
    size_t q = 0;
    while (q < d.size() && ((d[q] >= '0' && d[q] <= '9') || d[q] == ';')) ++q;
    if (q < d.size() && d[q] == 'q') {
        int params[3] = {0, 0, 0};
        int k = 0;
        for (size_t i = 0; i < q && k < 3; ++i) {
            if (d[i] == ';') ++k;
            else params[k] = std::min(params[k] * 10 + (d[i] - '0'), 100000);
        }
        auto image = std::make_shared<InlineImage>();
        int w = 0, h = 0;
        if (DecodeSixel(d.substr(q + 1), params[1] == 1, 0x000000, image->pixels, w, h)) {
            image->pixelWidth = w;
            image->pixelHeight = h;
            float dw = 0, dh = 0;
            FitImage(w, h, "auto", "auto", true, cols_, rows_, cellWidth_, cellHeight_, dw, dh);
            ShowImage(image, dw, dh);
        }
    }
    std::string().swap(dcsBuffer_);
}

// The Kitty graphics protocol: APC G key=value,... ; base64 payload. Images sent directly (t=d), as PNG (f=100) or raw
// RGB or RGBA pixels (f=24, 32), transmitted (a=t), displayed (a=p), both (a=T), deleted (a=d) or asked about (a=q).
// Compressed payloads and images read from files or shared memory aren't supported, and are answered with an error.
void Terminal::KittyGraphics(const std::string& command) {
    std::string control = command.substr(0, command.find(';'));
    std::string payload = command.find(';') == std::string::npos ? std::string() : command.substr(command.find(';') + 1);
    // Further pieces of an image (m=1 before) carry only m and the payload.
    if (!kittyPending_.empty() || !kittyPendingControl_.empty()) {
        kittyPending_ += payload;
        if (kittyPending_.size() > (64u << 20)) {
            kittyPending_.clear();
            kittyPendingControl_.clear();
            return;
        }
        if (control.find("m=1") != std::string::npos) return;
        control = kittyPendingControl_;
        payload.swap(kittyPending_);
        kittyPending_.clear();
        kittyPendingControl_.clear();
    } else if (control.find("m=1") != std::string::npos) {
        kittyPendingControl_ = control;
        kittyPending_ = payload;
        return;
    }
    std::map<std::string, std::string> keys;
    size_t start = 0;
    while (start <= control.size()) {
        const size_t end = control.find(',', start);
        const std::string part = control.substr(start, end == std::string::npos ? std::string::npos : end - start);
        const size_t eq = part.find('=');
        if (eq != std::string::npos) keys[part.substr(0, eq)] = part.substr(eq + 1);
        if (end == std::string::npos) break;
        start = end + 1;
    }
    auto num = [&](const char* k, int def) { return keys.count(k) ? std::atoi(keys[k].c_str()) : def; };
    const std::string action = keys.count("a") ? keys["a"] : "t";
    const uint32_t id = static_cast<uint32_t>(std::max(0, num("i", 0)));
    const int quiet = num("q", 0);
    auto reply = [&](const std::string& message) {
        const bool ok = message == "OK";
        if (!onResponse || id == 0 || (ok && quiet >= 1) || quiet >= 2) return;
        onResponse("\x1b_Gi=" + std::to_string(id) + ";" + message + "\x1b\\");
    };
    if (action == "d") {
        // Deleting: all, or by id. Lower case keeps the image to show again; upper case lets it go too.
        const std::string what = keys.count("d") ? keys["d"] : "a";
        const bool byId = what == "i" || what == "I";
        images_.erase(std::remove_if(images_.begin(), images_.end(),
                                     [&](const ImagePlacement& p) {
                                         return p.alt == usingAlt_ && (!byId || (p.image && p.image->kittyId == id));
                                     }),
                      images_.end());
        if (what == "A") kittyImages_.clear();
        if (what == "I") kittyImages_.erase(id);
        Touch();
        return;
    }
    std::shared_ptr<InlineImage> image;
    if (action == "t" || action == "T" || action == "q") {
        if (keys.count("t") && keys["t"] != "d") return reply("ENOTSUPPORTED:only direct transmission");
        if (keys.count("o")) return reply("ENOTSUPPORTED:compression");
        std::string data;
        if (!Base64Decode(payload, data)) return reply("EINVAL:bad base64");
        const int format = num("f", 32);
        image = std::make_shared<InlineImage>();
        image->kittyId = id;
        if (format == 100) {
            if (!ImageFileSize(data, image->pixelWidth, image->pixelHeight)) return reply("EBADPNG:not a PNG");
            image->file = std::move(data);
        } else if (format == 24 || format == 32) {
            const int w = num("s", 0), h = num("v", 0), bytes = format / 8;
            if (w <= 0 || h <= 0 || w > 8192 || h > 8192 || data.size() < static_cast<size_t>(w) * h * bytes)
                return reply("EINVAL:size");
            image->pixelWidth = w;
            image->pixelHeight = h;
            image->pixels.resize(static_cast<size_t>(w) * h);
            for (size_t i = 0; i < image->pixels.size(); ++i) {
                const auto* px = reinterpret_cast<const unsigned char*>(data.data()) + i * bytes;
                const uint32_t a = bytes == 4 ? px[3] : 255;
                image->pixels[i] = (a << 24) | (static_cast<uint32_t>(px[0]) << 16) | (static_cast<uint32_t>(px[1]) << 8) | px[2];
            }
        } else {
            return reply("EINVAL:format");
        }
        if (action == "q") return reply("OK");  // only asked whether it would work
        if (id) {
            image->id = NextImageId();
            kittyImages_[id] = image;
            size_t bytes = 0;
            for (const auto& [key, kept] : kittyImages_) bytes += kept->Bytes();
            while (kittyImages_.size() > 1 && (kittyImages_.size() > 256 || bytes > (256u << 20))) {  // the oldest goes
                const auto oldest = std::min_element(kittyImages_.begin(), kittyImages_.end(),
                                                     [](const auto& a, const auto& b) { return a.second->id < b.second->id; });
                bytes -= oldest->second->Bytes();
                kittyImages_.erase(oldest);
            }
        }
        if (action == "t") return reply("OK");
    } else if (action == "p") {
        auto it = kittyImages_.find(id);
        if (it == kittyImages_.end()) return reply("ENOENT:no such image");
        image = it->second;
    } else {
        return;
    }
    // Shown: in the cells asked for (c, r), or at its own size.
    const int c = num("c", 0), r = num("r", 0);
    const std::string widthSpec = c > 0 ? std::to_string(c) : "auto", heightSpec = r > 0 ? std::to_string(r) : "auto";
    float dw = 0, dh = 0;
    FitImage(image->pixelWidth, image->pixelHeight, widthSpec, heightSpec, !(c > 0 && r > 0), cols_, rows_, cellWidth_,
             cellHeight_, dw, dh);
    const int x = cx_, y = cy_;
    ShowImage(image, dw, dh);
    if (num("C", 0) == 1) {  // the cursor stays where it was
        cx_ = x;
        cy_ = std::min(y, rows_ - 1);
    }
    reply("OK");
}

const std::string& Terminal::LinkTarget(uint16_t id) const {
    static const std::string kNone;
    return id < links_.size() ? links_[id] : kNone;
}

int Terminal::ModeStatus(int mode, bool priv) const {
    auto status = [](bool on) { return on ? 1 : 2; };
    if (!priv) return mode == 4 ? status(insertMode_) : 0;
    switch (mode) {
        case 1: return status(appCursorKeys_);
        case 6: return status(originMode_);
        case 7: return status(autoWrap_);
        case 25: return status(cursorVisible_);
        case 47: case 1047: case 1049: return status(usingAlt_);
        case 9: case 1000: case 1002: case 1003: return status(mouseMode_ == mode);
        case 1004: return status(focusReporting_);
        case 2004: return status(bracketedPaste_);
        case 2026: return status(syncOutput_);
        default: return 0;
    }
}

Line Terminal::BlankLine() const {
    Line l;
    l.cells.assign(static_cast<size_t>(cols_), BlankCell());
    return l;
}

void Terminal::Reset() {
    pen_ = Cell();
    screen_.assign(static_cast<size_t>(rows_), BlankLine());
    altScreen_.assign(static_cast<size_t>(rows_), BlankLine());
    cx_ = cy_ = 0;
    pendingWrap_ = false;
    scrollTop_ = 0;
    scrollBottom_ = rows_ - 1;
    cursorVisible_ = true;
    appCursorKeys_ = false;
    bracketedPaste_ = false;
    autoWrap_ = true;
    originMode_ = false;
    insertMode_ = false;
    usingAlt_ = false;
    mouseMode_ = 0;
    decGraphics_ = false;
    focusReporting_ = false;
    syncOutput_ = false;
    keyFlags_.clear();
    altKeyFlags_.clear();
    progressState_ = progressValue_ = 0;
    images_.clear();
    state_ = State::Ground;
    tabStops_.assign(static_cast<size_t>(cols_), false);
    for (int i = 0; i < cols_; i += 8) tabStops_[static_cast<size_t>(i)] = true;
    Touch();
}

const Line& Terminal::GetLine(int64_t absLine) const {
    static const Line kEmpty;
    int64_t idx = absLine - dropped_;
    const auto& sb = ActiveScrollback();
    if (idx < 0) return kEmpty;
    if (idx < static_cast<int64_t>(sb.size())) return sb[static_cast<size_t>(idx)];
    idx -= static_cast<int64_t>(sb.size());
    if (idx < rows_) return screen_[static_cast<size_t>(idx)];
    return kEmpty;
}

std::u32string Terminal::LineText(int64_t absLine, bool trimRight) const {
    const Line& l = GetLine(absLine);
    std::u32string s;
    s.reserve(l.cells.size());
    for (const Cell& c : l.cells) {
        if (c.attrs & kWideSpacer) continue;
        s += c.ch ? c.ch : U' ';
    }
    if (trimRight) {
        while (!s.empty() && s.back() == U' ') s.pop_back();
    }
    return s;
}

std::string Terminal::LineUtf8(int64_t absLine, std::vector<int>& cellOfByte, std::vector<int>& cellEndOfByte) const {
    const Line& l = GetLine(absLine);
    std::string s;
    cellOfByte.clear();
    cellEndOfByte.clear();
    size_t keep = 0;  // bytes up to the last character that isn't a space
    for (size_t i = 0; i < l.cells.size(); ++i) {
        const Cell& c = l.cells[i];
        if (c.attrs & kWideSpacer) continue;
        const char32_t cp = c.ch ? c.ch : U' ';
        const size_t before = s.size();
        AppendUtf8(s, cp);
        const bool wide = i + 1 < l.cells.size() && (l.cells[i + 1].attrs & kWideSpacer);
        for (size_t b = before; b < s.size(); ++b) {
            cellOfByte.push_back(static_cast<int>(i));
            cellEndOfByte.push_back(static_cast<int>(i + (wide ? 2 : 1)));
        }
        if (cp != U' ') keep = s.size();
    }
    s.resize(keep);
    cellOfByte.resize(keep);
    cellEndOfByte.resize(keep);
    return s;
}

void Terminal::Feed(const char* data, size_t len) {
    for (size_t i = 0; i < len; ++i) {
        unsigned char b = static_cast<unsigned char>(data[i]);
        if (utfNeed_ > 0) {
            if ((b & 0xC0) == 0x80) {
                utfCp_ = (utfCp_ << 6) | (b & 0x3F);
                if (--utfNeed_ == 0) ProcessCodepoint(IsUtf8Codepoint(utfCp_, utfMore_) ? utfCp_ : 0xFFFD);
                continue;
            }
            utfNeed_ = 0;
            ProcessCodepoint(0xFFFD);
        }
        if (b < 0x80) {
            ProcessCodepoint(b);
        } else if ((b & 0xE0) == 0xC0) {
            utfCp_ = b & 0x1F; utfNeed_ = utfMore_ = 1;
        } else if ((b & 0xF0) == 0xE0) {
            utfCp_ = b & 0x0F; utfNeed_ = utfMore_ = 2;
        } else if ((b & 0xF8) == 0xF0) {
            utfCp_ = b & 0x07; utfNeed_ = utfMore_ = 3;
        } else {
            ProcessCodepoint(0xFFFD);
        }
    }
    Touch();
}

void Terminal::ProcessCodepoint(char32_t c) {
    // C0 controls are executed in most states (except inside OSC/DCS strings).
    switch (state_) {
        case State::Ground:
            if (c == 0x1B) { state_ = State::Escape; intermediates_.clear(); return; }
            if (c < 0x20 || c == 0x7F) { Execute(c); return; }
            Print(c);
            return;

        case State::Escape:
            if (c == 0x1B) return;
            if (c < 0x20) { Execute(c); return; }
            if (c == '[') {
                state_ = State::Csi;
                params_.clear();
                subParams_.clear();
                nextIsSub_ = false;
                paramHasValue_ = false;
                intermediates_.clear();
                privateMarker_ = 0;
                return;
            }
            if (c == ']') { state_ = State::Osc; oscBuffer_.clear(); return; }
            if (c == 'P' || c == 'X' || c == '^' || c == '_') {
                state_ = State::Dcs;
                dcsBuffer_.clear();
                // APC (ESC _) is marked, for Kitty graphics; SOS and PM are kept from being taken for anything.
                if (c == '_') dcsBuffer_ = "\x02";
                else if (c != 'P') dcsBuffer_ = "\x01";
                return;
            }
            if (c == '(' || c == ')' || c == '*' || c == '+') {
                intermediates_ = static_cast<char>(c);
                state_ = State::Charset;
                return;
            }
            if (c >= 0x20 && c <= 0x2F) { intermediates_ += static_cast<char>(c); state_ = State::EscapeIntermediate; return; }
            state_ = State::Ground;
            EscDispatch(c);
            return;

        case State::EscapeIntermediate:
            if (c >= 0x20 && c <= 0x2F) { intermediates_ += static_cast<char>(c); return; }
            state_ = State::Ground;
            EscDispatch(c);
            return;

        case State::Charset:
            if (intermediates_ == "(") decGraphics_ = (c == '0');
            state_ = State::Ground;
            return;

        case State::Csi:
            if (c == 0x1B) { state_ = State::Escape; intermediates_.clear(); return; }
            if (c < 0x20) { Execute(c); return; }
            if (c >= '0' && c <= '9') {
                if (!paramHasValue_) {
                    params_.push_back(0);
                    subParams_.push_back(nextIsSub_);
                    paramHasValue_ = true;
                }
                int& p = params_.back();
                if (p < 100000) p = p * 10 + static_cast<int>(c - '0');
                return;
            }
            if (c == ';' || c == ':') {
                if (!paramHasValue_) {
                    params_.push_back(-1);  // default marker
                    subParams_.push_back(nextIsSub_);
                }
                paramHasValue_ = false;
                nextIsSub_ = c == ':';
                return;
            }
            if (c == '?' || c == '>' || c == '<' || c == '=') { privateMarker_ = static_cast<char>(c); return; }
            if (c >= 0x20 && c <= 0x2F) { intermediates_ += static_cast<char>(c); return; }
            if (c >= 0x40 && c <= 0x7E) {
                state_ = State::Ground;
                CsiDispatch(c);
                return;
            }
            state_ = State::Ground;
            return;

        case State::Osc:
            if (c == 0x07) { OscDispatch(); state_ = State::Ground; return; }
            if (c == 0x1B) { state_ = State::OscEscape; return; }
            if (c == 0x9C) { OscDispatch(); state_ = State::Ground; return; }
            // Images (OSC 1337 File=) are long; anything else is cut short.
            if (oscBuffer_.size() < 65536 || (oscBuffer_.size() < (32u << 20) && oscBuffer_.rfind("1337;", 0) == 0))
                AppendUtf8(oscBuffer_, c);
            return;

        case State::OscEscape:
            if (c == '\\') { OscDispatch(); state_ = State::Ground; return; }
            OscDispatch();
            state_ = State::Escape;
            ProcessCodepoint(c);
            return;

        case State::Dcs:
            if (c == 0x1B) { state_ = State::DcsEscape; return; }
            if (c == 0x07 || c == 0x9C) { DcsDispatch(); state_ = State::Ground; return; }
            if (c < 0x80 && dcsBuffer_.size() < (32u << 20)) dcsBuffer_.push_back(static_cast<char>(c));
            return;

        case State::DcsEscape:
            if (c == '\\') {
                DcsDispatch();
                state_ = State::Ground;
            } else {
                state_ = State::Dcs;
            }
            return;
    }
}

void Terminal::Print(char32_t c) {
    if (decGraphics_) c = DecGraphic(c);
    int w = CharWidth(c);
    if (w == 0) return;  // combining characters are dropped in this simple model
    if (w == 2 && cols_ < 2) w = 1;  // a one-column terminal has no room for both halves: show the first, cut off

    if (pendingWrap_ && autoWrap_) {
        screen_[static_cast<size_t>(cy_)].wrapped = true;
        cx_ = 0;
        LineFeed();
    }
    pendingWrap_ = false;

    if (w == 2 && cx_ == cols_ - 1) {
        // Not enough room: wrap first.
        if (autoWrap_) {
            screen_[static_cast<size_t>(cy_)].cells[static_cast<size_t>(cx_)] = BlankCell();
            screen_[static_cast<size_t>(cy_)].wrapped = true;
            cx_ = 0;
            LineFeed();
        } else {
            return;
        }
    }

    if (insertMode_) InsertChars(w);
    if (!images_.empty()) DropImagesAt(AbsCursorLine(), cx_);

    Line& line = screen_[static_cast<size_t>(cy_)];
    // Overwriting half of a wide char: clear its partner.
    Cell& target = line.cells[static_cast<size_t>(cx_)];
    if ((target.attrs & kWideSpacer) && cx_ > 0) line.cells[static_cast<size_t>(cx_ - 1)] = BlankCell();
    if ((target.attrs & kWide) && cx_ + 1 < cols_) line.cells[static_cast<size_t>(cx_ + 1)] = BlankCell();

    Cell cell = pen_;
    cell.ch = c;
    cell.attrs &= static_cast<uint16_t>(~(kWide | kWideSpacer));
    if (w == 2) cell.attrs |= kWide;
    line.cells[static_cast<size_t>(cx_)] = cell;
    if (w == 2) {
        Cell spacer = pen_;
        spacer.ch = 0;
        spacer.attrs = static_cast<uint16_t>((spacer.attrs & ~kWide) | kWideSpacer);
        line.cells[static_cast<size_t>(cx_ + 1)] = spacer;
    }
    lastPrinted_ = c;

    cx_ += w;
    if (cx_ >= cols_) {
        cx_ = cols_ - 1;
        pendingWrap_ = true;
    }
}

void Terminal::Execute(char32_t c) {
    switch (c) {
        case 0x07:
            if (onBell) onBell();
            break;
        case 0x08:  // BS
            if (cx_ > 0) --cx_;
            pendingWrap_ = false;
            break;
        case 0x09: {  // HT
            int x = cx_ + 1;
            while (x < cols_ - 1 && !tabStops_[static_cast<size_t>(x)]) ++x;
            cx_ = std::min(x, cols_ - 1);
            pendingWrap_ = false;
            break;
        }
        case 0x0A: case 0x0B: case 0x0C:
            LineFeed();
            break;
        case 0x0D:
            cx_ = 0;
            pendingWrap_ = false;
            break;
        case 0x0E: case 0x0F:
            break;
        default:
            break;
    }
}

void Terminal::LineFeed() {
    pendingWrap_ = false;
    if (cy_ == scrollBottom_) {
        ScrollUp(scrollTop_, scrollBottom_, 1);
    } else if (cy_ < rows_ - 1) {
        ++cy_;
    }
}

void Terminal::ReverseIndex() {
    pendingWrap_ = false;
    if (cy_ == scrollTop_) {
        ScrollDown(scrollTop_, scrollBottom_, 1);
    } else if (cy_ > 0) {
        --cy_;
    }
}

void Terminal::ScrollUp(int top, int bottom, int n) {
    n = std::min(n, bottom - top + 1);
    for (int i = 0; i < n; ++i) {
        // Lines scrolled off the very top of the main screen go to scrollback.
        if (top == 0 && !usingAlt_ && maxScrollback_ > 0) {
            scrollback_.push_back(std::move(screen_[static_cast<size_t>(top)]));
            if (scrollback_.size() > maxScrollback_) {
                scrollback_.pop_front();
                ++dropped_;
                if (!images_.empty()) PruneImages();
            }
        }
        screen_.erase(screen_.begin() + top);
        screen_.insert(screen_.begin() + bottom, BlankLine());
    }
}

void Terminal::ScrollDown(int top, int bottom, int n) {
    n = std::min(n, bottom - top + 1);
    for (int i = 0; i < n; ++i) {
        screen_.erase(screen_.begin() + bottom);
        screen_.insert(screen_.begin() + top, BlankLine());
    }
}

void Terminal::ClampCursor() {
    cx_ = std::clamp(cx_, 0, cols_ - 1);
    cy_ = std::clamp(cy_, 0, rows_ - 1);
}

int Terminal::Param(size_t i, int def) const {
    if (i >= params_.size() || params_[i] < 0) return def;
    return params_[i];
}

void Terminal::EscDispatch(char32_t c) {
    if (!intermediates_.empty()) {
        if (intermediates_ == "#" && c == '8') {  // DECALN: fill with E
            for (auto& l : screen_)
                for (auto& cell : l.cells) { cell = Cell(); cell.ch = U'E'; }
        }
        return;
    }
    switch (c) {
        case '7': SaveCursor(); break;
        case '8': RestoreCursor(); break;
        case 'D': LineFeed(); break;
        case 'E': cx_ = 0; LineFeed(); break;
        case 'M': ReverseIndex(); break;
        case 'H': if (cx_ < cols_) tabStops_[static_cast<size_t>(cx_)] = true; break;
        case 'c': Reset(); break;
        case '=': case '>': break;  // keypad modes
        case '\\': break;           // stray ST
        default: break;
    }
}

void Terminal::SaveCursor() {
    Saved& s = usingAlt_ ? altSaved_ : saved_;
    s.x = cx_; s.y = cy_; s.pen = pen_; s.originMode = originMode_; s.decGraphics = decGraphics_;
}

void Terminal::RestoreCursor() {
    const Saved& s = usingAlt_ ? altSaved_ : saved_;
    cx_ = s.x; cy_ = s.y; pen_ = s.pen; originMode_ = s.originMode; decGraphics_ = s.decGraphics;
    pendingWrap_ = false;
    ClampCursor();
}

void Terminal::CsiDispatch(char32_t c) {
    if (paramHasValue_ == false && !params_.empty()) {
        params_.push_back(-1);
        subParams_.push_back(nextIsSub_);
    }
    const bool priv = privateMarker_ == '?';
    int n = std::max(1, Param(0, 1));

    if (!intermediates_.empty()) {
        if (intermediates_ == " " && c == 'q') return;  // DECSCUSR cursor style (ignored)
        if (intermediates_ == "$" && c == 'p') {        // DECRQM: is this mode set?
            if (onResponse) {
                const int mode = Param(0, 0);
                onResponse(std::string(priv ? "\x1b[?" : "\x1b[") + std::to_string(mode) + ";" +
                           std::to_string(ModeStatus(mode, priv)) + "$y");
            }
            return;
        }
        if (intermediates_ == "!" && c == 'p') {        // DECSTR soft reset
            pen_ = Cell(); cursorVisible_ = true; originMode_ = false; autoWrap_ = true; insertMode_ = false;
            scrollTop_ = 0; scrollBottom_ = rows_ - 1;
        }
        return;
    }
    if (privateMarker_ == '>' || privateMarker_ == '<' || privateMarker_ == '=') {
        if (c == 'c' && privateMarker_ == '>' && onResponse) onResponse("\x1b[>0;10;1c");
        if (c == 'u') {
            // The Kitty keyboard protocol: > pushes flags, < pops some, = sets the ones in force.
            auto& stack = usingAlt_ ? altKeyFlags_ : keyFlags_;
            const int flags = std::clamp(Param(0, 0), 0, 31);
            if (privateMarker_ == '>') {
                stack.push_back(flags);
                if (stack.size() > 16) stack.erase(stack.begin());
            } else if (privateMarker_ == '<') {
                for (int i = 0; i < std::max(1, Param(0, 1)) && !stack.empty(); ++i) stack.pop_back();
            } else {
                const int mode = Param(1, 1);
                int now = stack.empty() ? 0 : stack.back();
                now = mode == 2 ? (now | flags) : mode == 3 ? (now & ~flags) : flags;
                if (stack.empty()) stack.push_back(now);
                else stack.back() = now;
            }
        }
        return;
    }
    if (priv && c == 'u') {  // which Kitty keyboard flags are in force
        if (onResponse) onResponse("\x1b[?" + std::to_string(keyboardFlags()) + "u");
        return;
    }
    // With '?', only these mean much the same as without. The rest are something else entirely: vi's "ESC [ ? 4 m" asks
    // about keyboard modes, and is not an underline.
    if (priv && c != 'h' && c != 'l' && c != 'J' && c != 'K' && c != 'n') return;

    switch (c) {
        case '@': InsertChars(n); break;
        case 'A': cy_ = std::max(cy_ - n, cy_ >= scrollTop_ ? scrollTop_ : 0); pendingWrap_ = false; break;
        case 'B': case 'e': cy_ = std::min(cy_ + n, cy_ <= scrollBottom_ ? scrollBottom_ : rows_ - 1); pendingWrap_ = false; break;
        case 'C': case 'a': cx_ = std::min(cx_ + n, cols_ - 1); pendingWrap_ = false; break;
        case 'D': cx_ = std::max(cx_ - n, 0); pendingWrap_ = false; break;
        case 'E': cy_ = std::min(cy_ + n, rows_ - 1); cx_ = 0; pendingWrap_ = false; break;
        case 'F': cy_ = std::max(cy_ - n, 0); cx_ = 0; pendingWrap_ = false; break;
        case 'G': case '`': cx_ = std::clamp(n - 1, 0, cols_ - 1); pendingWrap_ = false; break;
        case 'H': case 'f': {
            int row = std::max(1, Param(0, 1)) - 1;
            int col = std::max(1, Param(1, 1)) - 1;
            if (originMode_) row += scrollTop_;
            cy_ = std::clamp(row, 0, rows_ - 1);
            cx_ = std::clamp(col, 0, cols_ - 1);
            pendingWrap_ = false;
            break;
        }
        case 'I': for (int i = std::min(n, cols_); i > 0; --i) Execute(0x09); break;
        case 'J': EraseInDisplay(Param(0, 0)); break;
        case 'K': EraseInLine(Param(0, 0)); break;
        case 'L':
            if (cy_ >= scrollTop_ && cy_ <= scrollBottom_) ScrollDown(cy_, scrollBottom_, n);
            cx_ = 0;
            break;
        case 'M':
            if (cy_ >= scrollTop_ && cy_ <= scrollBottom_) {
                // Delete lines inside the region; never pushes to scrollback.
                int nn = std::min(n, scrollBottom_ - cy_ + 1);
                for (int i = 0; i < nn; ++i) {
                    screen_.erase(screen_.begin() + cy_);
                    screen_.insert(screen_.begin() + scrollBottom_, BlankLine());
                }
            }
            cx_ = 0;
            break;
        case 'P': DeleteChars(n); break;
        case 'S': ScrollUp(scrollTop_, scrollBottom_, n); break;
        case 'T': if (!priv) ScrollDown(scrollTop_, scrollBottom_, n); break;
        case 'X': EraseChars(n); break;
        case 'Z': {  // CBT back tab
            for (int i = 0; i < n && cx_ > 0; ++i) {
                --cx_;
                while (cx_ > 0 && !tabStops_[static_cast<size_t>(cx_)]) --cx_;
            }
            break;
        }
        case 'b':  // REP
            // A screenful at most: a few bytes asking for thousands of lines, over and over, would hang the window.
            for (int i = std::min(n, cols_ * rows_); i > 0; --i) Print(lastPrinted_);
            break;
        case 'c':
            if (onResponse) onResponse("\x1b[?61;6;22c");
            break;
        case 'd': cy_ = std::clamp(n - 1, 0, rows_ - 1); pendingWrap_ = false; break;
        case 'g':
            if (Param(0, 0) == 0 && cx_ < cols_) tabStops_[static_cast<size_t>(cx_)] = false;
            else if (Param(0, 0) == 3) std::fill(tabStops_.begin(), tabStops_.end(), false);
            break;
        case 'h': case 'l':
            for (size_t i = 0; i < std::max<size_t>(1, params_.size()); ++i) SetMode(Param(i, 0), priv, c == 'h');
            break;
        case 'm': Sgr(); break;
        case 'n':
            if (!onResponse) break;
            if (Param(0, 0) == 5 && !priv) onResponse("\x1b[0n");
            else if (Param(0, 0) == 6)
                onResponse((priv ? "\x1b[?" : "\x1b[") + std::to_string(cy_ + 1) + ";" + std::to_string(cx_ + 1) + "R");
            break;
        case 'r': {
            int top = std::max(1, Param(0, 1)) - 1;
            int bottom = (Param(1, rows_) <= 0 ? rows_ : Param(1, rows_)) - 1;
            bottom = std::min(bottom, rows_ - 1);
            if (top < bottom) {
                scrollTop_ = top;
                scrollBottom_ = bottom;
                cx_ = 0;
                cy_ = originMode_ ? scrollTop_ : 0;
                pendingWrap_ = false;
            }
            break;
        }
        case 's': if (!priv) SaveCursor(); break;
        case 'u': if (!priv) RestoreCursor(); break;
        case 't': break;  // window manipulation (ignored)
        default: break;
    }
    ClampCursor();
}

void Terminal::SetMode(int mode, bool priv, bool on) {
    if (!priv) {
        if (mode == 4) insertMode_ = on;
        return;
    }
    switch (mode) {
        case 1: appCursorKeys_ = on; break;
        case 6: originMode_ = on; cx_ = 0; cy_ = on ? scrollTop_ : 0; break;
        case 7: autoWrap_ = on; break;
        case 25: cursorVisible_ = on; break;
        case 47: case 1047: SwitchAltScreen(on, false); break;
        case 1049: SwitchAltScreen(on, true); break;
        case 1048: if (on) SaveCursor(); else RestoreCursor(); break;
        case 2004: bracketedPaste_ = on; break;
        case 1004: focusReporting_ = on; break;
        case 2026: syncOutput_ = on; break;
        case 9: case 1000: case 1002: case 1003: mouseMode_ = on ? mode : 0; break;
        default: break;
    }
}

void Terminal::SwitchAltScreen(bool on, bool saveCursor) {
    if (on == usingAlt_) return;
    if (on) {
        if (saveCursor) SaveCursor();
        std::swap(screen_, altScreen_);
        usingAlt_ = true;
        for (auto& l : screen_) l = BlankLine();
    } else {
        std::swap(screen_, altScreen_);
        usingAlt_ = false;
        if (saveCursor) RestoreCursor();
        // The alternate screen's images go with it.
        images_.erase(std::remove_if(images_.begin(), images_.end(), [](const ImagePlacement& p) { return p.alt; }),
                      images_.end());
    }
    pendingWrap_ = false;
    ClampCursor();
}

void Terminal::EraseInDisplay(int mode) {
    pendingWrap_ = false;
    if (mode == 0) {
        EraseInLine(0);
        for (int y = cy_ + 1; y < rows_; ++y) screen_[static_cast<size_t>(y)] = BlankLine();
    } else if (mode == 1) {
        EraseInLine(1);
        for (int y = 0; y < cy_; ++y) screen_[static_cast<size_t>(y)] = BlankLine();
    } else if (mode == 2) {
        for (auto& l : screen_) l = BlankLine();
        const int64_t top = screenTop();
        // Commands whose lines were on the screen are gone with them (cls, clear), and one that reached into it ends
        // where the screen began.
        if (!usingAlt_) {
            marks_.erase(std::remove_if(marks_.begin(), marks_.end(), [&](const CommandMark& m) { return m.promptLine >= top; }),
                         marks_.end());
            for (CommandMark& m : marks_) {
                if (m.commandLine >= top) m.commandLine = -1;
                if (m.outputLine >= top) m.outputLine = -1;
                if (m.endLine > top || (m.endLine < 0 && m.promptLine < top)) m.endLine = top;
            }
        }
        images_.erase(std::remove_if(images_.begin(), images_.end(),
                                     [&](const ImagePlacement& p) { return p.alt == usingAlt_ && p.line + p.rows > top; }),
                      images_.end());
    } else if (mode == 3) {
        dropped_ += static_cast<int64_t>(scrollback_.size());
        scrollback_.clear();
        PruneImages();
    }
}

void Terminal::EraseInLine(int mode) {
    pendingWrap_ = false;
    Line& line = screen_[static_cast<size_t>(cy_)];
    int from = 0, to = cols_;
    if (mode == 0) from = cx_;
    else if (mode == 1) to = cx_ + 1;
    for (int x = from; x < to && x < cols_; ++x) line.cells[static_cast<size_t>(x)] = BlankCell();
    if (mode != 1) line.wrapped = false;
}

void Terminal::InsertChars(int n) {
    Line& line = screen_[static_cast<size_t>(cy_)];
    n = std::min(n, cols_ - cx_);
    line.cells.insert(line.cells.begin() + cx_, static_cast<size_t>(n), BlankCell());
    line.cells.resize(static_cast<size_t>(cols_));
}

void Terminal::DeleteChars(int n) {
    Line& line = screen_[static_cast<size_t>(cy_)];
    n = std::min(n, cols_ - cx_);
    line.cells.erase(line.cells.begin() + cx_, line.cells.begin() + cx_ + n);
    line.cells.resize(static_cast<size_t>(cols_), BlankCell());
    pendingWrap_ = false;
}

void Terminal::EraseChars(int n) {
    Line& line = screen_[static_cast<size_t>(cy_)];
    for (int x = cx_; x < cx_ + n && x < cols_; ++x) line.cells[static_cast<size_t>(x)] = BlankCell();
    pendingWrap_ = false;
}

void Terminal::Sgr() {
    if (params_.empty()) { pen_ = Cell(); return; }
    for (size_t i = 0; i < params_.size(); ++i) {
        int p = params_[i] < 0 ? 0 : params_[i];
        // Parts written with ':' belong to this parameter, such as the style in 4:3 or the colour in 38:2::r:g:b.
        size_t subs = 0;
        while (i + 1 + subs < params_.size() && subParams_[i + 1 + subs]) ++subs;
        if (subs > 0) {
            auto sub = [&](size_t k) { return Param(i + 1 + k, 0); };
            if (p == 4) {
                pen_.attrs &= static_cast<uint16_t>(~kAnyUnderline);
                switch (sub(0)) {
                    case 0: break;
                    case 2: pen_.attrs |= kDoubleUnderline; break;
                    case 3: pen_.attrs |= kCurlyUnderline; break;
                    case 4: pen_.attrs |= kDottedUnderline; break;
                    case 5: pen_.attrs |= kDashedUnderline; break;
                    default: pen_.attrs |= kUnderline; break;  // 1, and styles from the future
                }
            } else if (p == 38 || p == 48 || p == 58) {
                const int mode = sub(0);
                Color col = kDefaultColor;
                bool ok = true;
                if (mode == 5 && subs >= 2) col = PaletteColor(sub(1));
                else if (mode == 2 && subs >= 5) col = RgbColor(sub(2), sub(3), sub(4));  // with a colour space
                else if (mode == 2 && subs == 4) col = RgbColor(sub(1), sub(2), sub(3));
                else ok = false;
                if (ok) (p == 38 ? pen_.fg : p == 48 ? pen_.bg : pen_.underline) = col;
            }
            // Others are recognised and left out.
            i += subs;
            continue;
        }
        switch (p) {
            case 0: { Cell fresh; pen_ = fresh; break; }
            case 1: pen_.attrs |= kBold; break;
            case 2: pen_.attrs |= kFaint; break;
            case 3: pen_.attrs |= kItalic; break;
            case 4: pen_.attrs = static_cast<uint16_t>((pen_.attrs & ~kAnyUnderline) | kUnderline); break;
            case 5: case 6: pen_.attrs |= kBlink; break;
            case 7: pen_.attrs |= kInverse; break;
            case 8: pen_.attrs |= kInvisible; break;
            case 9: pen_.attrs |= kStrike; break;
            case 21: pen_.attrs = static_cast<uint16_t>((pen_.attrs & ~kAnyUnderline) | kDoubleUnderline); break;
            case 22: pen_.attrs &= static_cast<uint16_t>(~(kBold | kFaint)); break;
            case 23: pen_.attrs &= static_cast<uint16_t>(~kItalic); break;
            case 24: pen_.attrs &= static_cast<uint16_t>(~kAnyUnderline); break;
            case 25: pen_.attrs &= static_cast<uint16_t>(~kBlink); break;
            case 27: pen_.attrs &= static_cast<uint16_t>(~kInverse); break;
            case 28: pen_.attrs &= static_cast<uint16_t>(~kInvisible); break;
            case 29: pen_.attrs &= static_cast<uint16_t>(~kStrike); break;
            case 39: pen_.fg = kDefaultColor; break;
            case 49: pen_.bg = kDefaultColor; break;
            case 59: pen_.underline = kDefaultColor; break;
            case 38: case 48: case 58: {
                Color col = kDefaultColor;
                int mode = Param(i + 1, -1);
                if (mode == 5) {
                    col = PaletteColor(Param(i + 2, 0));
                    i += 2;
                } else if (mode == 2) {
                    col = RgbColor(Param(i + 2, 0), Param(i + 3, 0), Param(i + 4, 0));
                    i += 4;
                } else {
                    break;
                }
                (p == 38 ? pen_.fg : p == 48 ? pen_.bg : pen_.underline) = col;
                break;
            }
            default:
                if (p >= 30 && p <= 37) pen_.fg = PaletteColor(p - 30);
                else if (p >= 40 && p <= 47) pen_.bg = PaletteColor(p - 40);
                else if (p >= 90 && p <= 97) pen_.fg = PaletteColor(p - 90 + 8);
                else if (p >= 100 && p <= 107) pen_.bg = PaletteColor(p - 100 + 8);
                break;
        }
    }
}

void Terminal::OscDispatch() {
    size_t semi = oscBuffer_.find(';');
    std::string cmd = oscBuffer_.substr(0, semi);
    std::string arg = semi == std::string::npos ? std::string() : oscBuffer_.substr(semi + 1);
    if (cmd == "0" || cmd == "2") {
        title_ = arg;
        if (onTitle) onTitle(title_);
    } else if (cmd == "7") {
        // file://host/path
        std::string path = arg;
        if (path.rfind("file://", 0) == 0) {
            size_t slash = path.find('/', 7);
            path = slash == std::string::npos ? std::string() : path.substr(slash);
        }
        cwd_ = path;
    } else if (cmd == "8") {
        // OSC 8 ; params ; URI: what is printed from here on leads there, until an empty URI.
        const size_t uriAt = arg.find(';');
        const std::string uri = uriAt == std::string::npos ? std::string() : arg.substr(uriAt + 1);
        if (uri.empty() || uri.size() > 2048) {
            pen_.link = 0;
        } else {
            auto it = linkIds_.find(uri);
            if (it != linkIds_.end()) {
                pen_.link = it->second;
            } else if (links_.size() < 60000) {
                const uint16_t id = static_cast<uint16_t>(links_.size());
                links_.push_back(uri);
                linkIds_[uri] = id;
                pen_.link = id;
            } else {
                pen_.link = 0;  // too many to remember
            }
        }
    } else if (cmd == "1337" && arg.rfind("File=", 0) == 0) {
        ITermFile file;
        int w = 0, h = 0;
        if (ParseITermFile(arg, file) && file.args["inline"] == "1" && ImageFileSize(file.data, w, h)) {
            auto image = std::make_shared<InlineImage>();
            image->pixelWidth = w;
            image->pixelHeight = h;
            image->file = std::move(file.data);
            float dw = 0, dh = 0;
            FitImage(w, h, file.args["width"], file.args["height"], file.args["preserveAspectRatio"] != "0", cols_, rows_,
                     cellWidth_, cellHeight_, dw, dh);
            ShowImage(image, dw, dh);
        }
    } else if (cmd == "777") {
        // OSC 777 ; notify ; title ; body
        if (arg.rfind("notify;", 0) == 0) {
            const std::string rest = arg.substr(7);
            const size_t split = rest.find(';');
            if (onNotify) onNotify(rest.substr(0, split), split == std::string::npos ? std::string() : rest.substr(split + 1));
        }
    } else if (cmd == "9" && arg.rfind("4;", 0) == 0) {
        // OSC 9 ; 4 ; state ; value: progress, as Windows Terminal shows it.
        const std::string numbers = arg.substr(2);
        const size_t split = numbers.find(';');
        const int state = std::atoi(numbers.c_str());
        const int value = split == std::string::npos ? 0 : std::atoi(numbers.c_str() + split + 1);
        progressState_ = std::clamp(state, 0, 4);
        progressValue_ = std::clamp(value, 0, 100);
    } else if (cmd == "9" && !arg.empty() && !std::isdigit(static_cast<unsigned char>(arg[0]))) {
        // OSC 9 ; message: a notification (ConEmu's numbered OSC 9 commands are something else).
        if (onNotify) onNotify(std::string(), arg);
    } else if (cmd == "9" && arg.rfind("9;", 0) == 0) {
        // Windows Terminal style CWD: OSC 9;9;"C:\path"
        std::string path = arg.substr(2);
        if (path.size() >= 2 && path.front() == '"' && path.back() == '"') path = path.substr(1, path.size() - 2);
        cwd_ = path;
    } else if (cmd == "133" && !arg.empty()) {
        int64_t line = AbsCursorLine();
        // A shell that marks its prompt and command but not where output starts (no C): it starts on the line after
        // the command.
        if ((arg[0] == 'A' || arg[0] == 'D') && !marks_.empty() && marks_.back().commandLine >= 0 &&
            marks_.back().outputLine < 0)
            marks_.back().outputLine = std::min(marks_.back().commandLine + 1, line);
        switch (arg[0]) {
            case 'A': {
                ++promptCount_;
                lastExitCode_ = pendingExitCode_;
                pendingExitCode_ = -1;
                CommandMark m;
                m.promptLine = line;
                marks_.push_back(m);
                if (marks_.size() > 5000) marks_.erase(marks_.begin());
                break;
            }
            case 'B':
                if (!marks_.empty()) {
                    marks_.back().commandLine = line;
                    marks_.back().commandColumn = cx_;
                }
                break;
            case 'C':
                if (!marks_.empty()) {
                    marks_.back().outputLine = line;
                    if (!marks_.back().startedMs) marks_.back().startedMs = Now();
                }
                break;
            case 'D':
                // The exit code counts even when the command's mark has gone (cleared with the screen).
                pendingExitCode_ = arg.size() > 2 ? std::atoi(arg.c_str() + 2) : -1;
                if (!marks_.empty() && marks_.back().endLine < 0) {  // only a command still open
                    marks_.back().endLine = line;
                    marks_.back().finishedMs = Now();
                    if (arg.size() > 2) marks_.back().exitCode = std::atoi(arg.c_str() + 2);
                }
                break;
            default: break;
        }
    }
    oscBuffer_.clear();
}

uint64_t Terminal::Now() const {
    if (clock) return clock();
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                     std::chrono::steady_clock::now().time_since_epoch()).count()) + 1;  // never 0
}

void Terminal::NoteCommandStarted() {
    if (marks_.empty()) return;
    CommandMark& m = marks_.back();
    if (m.commandLine >= 0 && m.outputLine < 0 && m.endLine < 0 && !m.startedMs) m.startedMs = Now();
}

std::u32string Terminal::CommandText(const CommandMark& m) const {
    if (m.commandLine < firstLine() || m.commandLine >= endLine() || m.commandColumn < 0) return {};
    // The lines it wrapped onto, up to where its output began or it finished.
    int64_t last = m.commandLine;
    const int64_t limit = m.outputLine > m.commandLine ? m.outputLine : m.endLine > m.commandLine ? m.endLine : endLine();
    while (last + 1 < limit && last + 1 < endLine() && GetLine(last).wrapped) ++last;
    std::u32string text = GetText(m.commandLine, m.commandColumn, last, cols_, false);
    while (!text.empty() && (text.back() == U' ' || text.back() == U'\r' || text.back() == U'\n')) text.pop_back();
    size_t start = 0;
    while (start < text.size() && text[start] == U' ') ++start;
    return text.substr(start);
}

void Terminal::Resize(int cols, int rows) {
    cols = std::max(1, cols);
    rows = std::max(1, rows);
    if (cols == cols_ && rows == rows_) return;
    remap_.clear();

    // Rows a program kept out of its scroll region (apt's progress bar on the bottom row) are its own, drawn again at
    // the new size: the old ones go, rather than staying where the bottom used to be, a bar more at every resize.
    if (!usingAlt_ && (scrollTop_ > 0 || scrollBottom_ < rows_ - 1)) {
        for (int y = 0; y < rows_; ++y)
            if (y < scrollTop_ || y > scrollBottom_) {
                Line& l = screen_[static_cast<size_t>(y)];
                std::fill(l.cells.begin(), l.cells.end(), Cell());
                l.wrapped = false;
            }
    }

    auto resizeLines = [&](std::vector<Line>& lines) {
        for (auto& l : lines) l.cells.resize(static_cast<size_t>(cols), Cell());
    };
    Line blank;
    blank.cells.assign(static_cast<size_t>(cols), Cell());

    if (cols != cols_ && !usingAlt_) {
        ReflowMain(cols, rows);  // the main screen's rows and columns
        resizeLines(altScreen_);
        altScreen_.resize(static_cast<size_t>(rows), blank);
    } else if (cols != cols_) {
        // The main screen is re-wrapped behind the alternate one too (vim, less), as other terminals do, with the
        // cursor saved as the program switched. Only cut and padded, its rows kept their marks as wrapped, and the
        // next re-wrap joined them with the padding inside.
        std::swap(screen_, altScreen_);
        const int altX = cx_, altY = cy_;
        cx_ = std::clamp(saved_.x, 0, cols_ - 1);
        cy_ = std::clamp(saved_.y, 0, rows_ - 1);
        ReflowMain(cols, rows);
        saved_.x = cx_;
        saved_.y = cy_;
        cx_ = altX;
        cy_ = altY;
        std::swap(screen_, altScreen_);
        resizeLines(screen_);  // the alternate screen: cut, for the program to draw again
        screen_.resize(static_cast<size_t>(rows), blank);
    } else {
        resizeLines(screen_);
        resizeLines(altScreen_);

        // Height change: shrink pushes lines above the cursor into scrollback; grow adds rows below, leaving the
        // cursor on its row. The pseudoconsole does the same with its copy of the screen and then writes to rows by
        // number (Command Prompt redraws what is being typed at its cursor's row), so pulling lines back out of the
        // scrollback would put that on the wrong row.
        if (rows < rows_) {
            int excess = rows_ - rows;
            int pushable = std::max(0, std::min(excess, cy_ - (rows - 1)));
            for (int i = 0; i < pushable; ++i) {
                if (!usingAlt_) {
                    scrollback_.push_back(std::move(screen_.front()));
                    if (scrollback_.size() > maxScrollback_) {
                        scrollback_.pop_front();
                        ++dropped_;
                        if (!images_.empty()) PruneImages();
                    }
                }
                screen_.erase(screen_.begin());
            }
            cy_ -= pushable;
            screen_.resize(static_cast<size_t>(rows));
            altScreen_.resize(static_cast<size_t>(rows));
        } else if (rows > rows_) {
            while (static_cast<int>(screen_.size()) < rows) screen_.push_back(blank);
            while (static_cast<int>(altScreen_.size()) < rows) altScreen_.push_back(blank);
        }
    }

    cols_ = cols;
    rows_ = rows;
    scrollTop_ = 0;
    scrollBottom_ = rows_ - 1;
    tabStops_.assign(static_cast<size_t>(cols_), false);
    for (int i = 0; i < cols_; i += 8) tabStops_[static_cast<size_t>(i)] = true;
    pendingWrap_ = false;
    ClampCursor();
    Touch();
}

namespace {

// Text, or something drawn without text (inverse, underline, a link): what a line's length is measured to.
bool HasContent(const Cell& c) {
    return (c.ch != U' ' && c.ch != 0) || (c.attrs & (kInverse | kAnyUnderline | kStrike)) || c.link != 0;
}

// Nothing on it at all, not even a background colour.
bool IsEmptyLine(const Line& l) {
    for (const Cell& c : l.cells)
        if (HasContent(c) || c.bg != kDefaultColor) return false;
    return true;
}

}  // namespace

// The main screen and its scrollback as logical lines (rows joined where the terminal wrapped them), each wrapped
// again at the new width. A line whose content fits is cut or padded, keeping its colours, as without reflow: so a
// program's full-width row, ended by moving the cursor rather than by wrapping, stays one row. A wide character
// that would be split goes to the next row. Rows below both the cursor and the last with anything on them are
// dropped, and the screen starts where its old top row went (see below).
void Terminal::ReflowMain(int cols, int rows) {
    const size_t newCols = static_cast<size_t>(cols);
    const int64_t base = dropped_;
    std::vector<Line> all;
    all.reserve(scrollback_.size() + screen_.size());
    for (Line& l : scrollback_) all.push_back(std::move(l));
    const int64_t oldCursor = static_cast<int64_t>(all.size()) + cy_;
    int64_t savedLine = static_cast<int64_t>(all.size()) + saved_.y;
    for (Line& l : screen_) all.push_back(std::move(l));
    scrollback_.clear();
    screen_.clear();

    int64_t end = oldCursor + 1;
    for (int64_t i = static_cast<int64_t>(all.size()); i > end; --i)
        if (!IsEmptyLine(all[static_cast<size_t>(i - 1)])) {
            end = i;
            break;
        }

    // Each logical line: its first old row, its rows' starting offsets in it (old rows can differ in width, as
    // scrollback keeps the width a line had), and its first new row with the offsets the new rows start at.
    struct Logical {
        int64_t oldFirst = 0;
        std::vector<size_t> oldStarts, newStarts;
        int64_t newFirst = 0;
    };
    std::vector<Logical> logicals;
    std::vector<int32_t> logicalOf(all.size(), -1);
    std::vector<Line> out;
    out.reserve(static_cast<size_t>(end));
    std::vector<Cell> cells;
    int64_t newCursor = 0;
    int newCx = 0;

    for (int64_t i = 0; i < end;) {
        int64_t j = i;
        while (j + 1 < end && all[static_cast<size_t>(j)].wrapped) ++j;
        Logical lg;
        lg.oldFirst = i;
        lg.newFirst = static_cast<int64_t>(out.size());
        cells.clear();
        for (int64_t k = i; k <= j; ++k) {
            lg.oldStarts.push_back(cells.size());
            logicalOf[static_cast<size_t>(k)] = static_cast<int32_t>(logicals.size());
            auto& rowCells = all[static_cast<size_t>(k)].cells;
            cells.insert(cells.end(), std::make_move_iterator(rowCells.begin()), std::make_move_iterator(rowCells.end()));
        }
        size_t content = 0;
        for (size_t c = cells.size(); c > 0; --c)
            if (HasContent(cells[c - 1])) {
                content = c;
                break;
            }
        size_t cursorOffset = 0;
        const bool hasCursor = oldCursor >= i && oldCursor <= j;
        if (hasCursor) {
            cursorOffset = lg.oldStarts[static_cast<size_t>(oldCursor - i)] + static_cast<size_t>(cx_);
            content = std::max(content, cursorOffset + 1);  // the cursor stays on a row of its line
        }

        size_t pos = 0;
        do {
            lg.newStarts.push_back(pos);
            size_t take = pos < cells.size() ? std::min(newCols, cells.size() - pos) : 0;
            if (take == newCols && take > 1 && pos + take < content && (cells[pos + take - 1].attrs & kWide)) --take;
            Line row;
            row.cells.reserve(newCols);
            for (size_t t = 0; t < take; ++t) row.cells.push_back(cells[pos + t]);
            row.cells.resize(newCols, Cell());
            pos += std::max<size_t>(take, 1);
            row.wrapped = pos < content;
            out.push_back(std::move(row));
        } while (pos < content);

        if (hasCursor) {
            const size_t r = static_cast<size_t>(std::upper_bound(lg.newStarts.begin(), lg.newStarts.end(), cursorOffset) -
                                                 lg.newStarts.begin()) - 1;
            newCursor = lg.newFirst + static_cast<int64_t>(r);
            newCx = static_cast<int>(std::min(cursorOffset - lg.newStarts[r], newCols - 1));
        }
        logicals.push_back(std::move(lg));
        i = j + 1;
    }

    // Where an old position is now, as an index into `out` and a column. Rows that were dropped (blank, below the
    // content) follow on after it.
    auto mapPos = [&](int64_t oldIdx, int col) -> std::pair<int64_t, int> {
        if (oldIdx < 0) return {oldIdx, col};
        if (oldIdx >= end) return {static_cast<int64_t>(out.size()) + (oldIdx - end), col};
        const Logical& lg = logicals[static_cast<size_t>(logicalOf[static_cast<size_t>(oldIdx)])];
        const size_t offset = lg.oldStarts[static_cast<size_t>(oldIdx - lg.oldFirst)] + static_cast<size_t>(std::max(0, col));
        const size_t r = static_cast<size_t>(std::upper_bound(lg.newStarts.begin(), lg.newStarts.end(), offset) -
                                             lg.newStarts.begin()) - 1;
        return {lg.newFirst + static_cast<int64_t>(r), static_cast<int>(std::min(offset - lg.newStarts[r], newCols - 1))};
    };

    // The screen starts where its old top row went, as the pseudoconsole's copy of it does (it has no scrollback to
    // bring back); further down only if the cursor would be below the bottom.
    const int64_t total = static_cast<int64_t>(out.size());
    const int64_t oldTop = oldCursor - cy_;
    int64_t top = oldTop < end ? mapPos(oldTop, 0).first : std::max<int64_t>(0, newCursor - cy_);
    if (newCursor - top >= rows) top = newCursor - rows + 1;
    top = std::clamp<int64_t>(top, 0, std::max<int64_t>(0, total - 1));
    for (int64_t k = 0; k < total; ++k) {
        Line& l = out[static_cast<size_t>(k)];
        if (k < top) scrollback_.push_back(std::move(l));
        else if (k < top + rows) screen_.push_back(std::move(l));
    }
    Line blank;
    blank.cells.assign(newCols, Cell());
    while (static_cast<int>(screen_.size()) < rows) screen_.push_back(blank);
    cy_ = static_cast<int>(newCursor - top);
    cx_ = newCx;
    saved_.y = static_cast<int>(std::clamp<int64_t>(mapPos(savedLine, 0).first - top, 0, rows - 1));

    // Lines, marks and images keep their absolute numbers' base: line `base + k` is out[k].
    remapBase_ = base;
    remap_.resize(all.size());
    for (size_t k = 0; k < all.size(); ++k) remap_[k] = base + mapPos(static_cast<int64_t>(k), 0).first;
    auto remapLine = [&](int64_t& line, int col = 0) -> int {
        if (line < base) return col;
        auto p = mapPos(line - base, col);
        line = base + p.first;
        return p.second;
    };
    for (CommandMark& m : marks_) {
        if (m.promptLine >= 0) remapLine(m.promptLine);
        if (m.commandLine >= 0) {
            const int col = remapLine(m.commandLine, std::max(0, m.commandColumn));
            if (m.commandColumn >= 0) m.commandColumn = col;
        }
        if (m.outputLine >= 0) remapLine(m.outputLine);
        if (m.endLine >= 0) remapLine(m.endLine);
    }
    for (ImagePlacement& p : images_)
        if (!p.alt) p.col = remapLine(p.line, p.col);

    while (scrollback_.size() > maxScrollback_) {
        scrollback_.pop_front();
        ++dropped_;
    }
    if (!images_.empty()) PruneImages();
}

int64_t Terminal::RemapLine(int64_t oldAbsLine) const {
    if (remap_.empty() || oldAbsLine < remapBase_) return oldAbsLine;
    const int64_t k = oldAbsLine - remapBase_;
    if (k >= static_cast<int64_t>(remap_.size())) return remap_.back() + (k - static_cast<int64_t>(remap_.size()) + 1);
    return remap_[static_cast<size_t>(k)];
}

std::u32string Terminal::GetText(int64_t startLine, int startCol, int64_t endLine, int endCol, bool block) const {
    if (startLine > endLine || (startLine == endLine && startCol > endCol)) {
        std::swap(startLine, endLine);
        std::swap(startCol, endCol);
    }
    if (block && startCol > endCol) std::swap(startCol, endCol);
    std::u32string out;
    for (int64_t ln = startLine; ln <= endLine; ++ln) {
        const Line& l = GetLine(ln);
        int from = 0, to = static_cast<int>(l.cells.size());
        if (block) {
            from = startCol;
            to = std::min(endCol, to);
        } else {
            if (ln == startLine) from = startCol;
            if (ln == endLine) to = std::min(endCol, to);
        }
        std::u32string seg;
        for (int x = std::max(0, from); x < to; ++x) {
            const Cell& c = l.cells[static_cast<size_t>(x)];
            if (c.attrs & kWideSpacer) continue;
            seg += c.ch ? c.ch : U' ';
        }
        bool softWrapped = !block && l.wrapped && ln != endLine;
        if (!softWrapped) {
            while (!seg.empty() && seg.back() == U' ') seg.pop_back();
        }
        out += seg;
        if (ln != endLine && !softWrapped) out += U"\r\n";
    }
    return out;
}

std::u32string Terminal::GetAllText() const {
    int64_t last = endLine() - 1;
    // Trim trailing empty lines.
    while (last > firstLine() && LineText(last).empty()) --last;
    return GetText(firstLine(), 0, last, cols_, false);
}

std::vector<SearchMatch> Terminal::Search(const std::u32string& needle, bool caseSensitive) const {
    std::vector<SearchMatch> out;
    if (needle.empty()) return out;
    auto fold = [&](char32_t c) -> char32_t {
        if (caseSensitive) return c;
        if (c < 0x10000) return static_cast<char32_t>(std::towlower(static_cast<wint_t>(c)));
        return c;
    };
    std::u32string n;
    for (char32_t c : needle) n += fold(c);
    for (int64_t ln = firstLine(); ln < endLine(); ++ln) {
        const Line& l = GetLine(ln);
        // Map visible chars to columns (skip wide spacers).
        std::u32string text;
        std::vector<int> cols;
        for (size_t x = 0; x < l.cells.size(); ++x) {
            if (l.cells[x].attrs & kWideSpacer) continue;
            text += fold(l.cells[x].ch ? l.cells[x].ch : U' ');
            cols.push_back(static_cast<int>(x));
        }
        size_t pos = 0;
        while ((pos = text.find(n, pos)) != std::u32string::npos) {
            int startCol = cols[pos];
            int endIdx = static_cast<int>(pos + n.size()) - 1;
            int endCol = cols[static_cast<size_t>(endIdx)] + ((l.cells[static_cast<size_t>(cols[static_cast<size_t>(endIdx)])].attrs & kWide) ? 2 : 1);
            out.push_back({ln, startCol, endCol - startCol});
            pos += n.size();
        }
    }
    return out;
}

}  // namespace tn
