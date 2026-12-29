#include "Images.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace tn {

namespace {

constexpr int kMaxSide = 8192;           // pixels, either way
constexpr size_t kMaxPixels = 16u << 20; // in all
constexpr size_t kMaxFilePixels = 50000000;  // of a file, which can be a photo; a tiny file can hold a huge plain one
constexpr int kMaxRows = 500;            // cells; the cursor moves down past every one

uint32_t Be32(const std::string& d, size_t at) {
    return (static_cast<uint32_t>(static_cast<unsigned char>(d[at])) << 24) |
           (static_cast<uint32_t>(static_cast<unsigned char>(d[at + 1])) << 16) |
           (static_cast<uint32_t>(static_cast<unsigned char>(d[at + 2])) << 8) | static_cast<unsigned char>(d[at + 3]);
}
uint32_t Le16(const std::string& d, size_t at) {
    return static_cast<unsigned char>(d[at]) | (static_cast<uint32_t>(static_cast<unsigned char>(d[at + 1])) << 8);
}
uint32_t Be16(const std::string& d, size_t at) {
    return (static_cast<uint32_t>(static_cast<unsigned char>(d[at])) << 8) | static_cast<unsigned char>(d[at + 1]);
}

// The VT340's 16 colours, which Sixel starts with.
const uint32_t kSixelPalette[16] = {0x000000, 0x3333CC, 0xCC2121, 0x33CC33, 0xCC33CC, 0x33CCCC, 0xCCCC33, 0x878787,
                                    0x424242, 0x545499, 0x994242, 0x549954, 0x995499, 0x549999, 0x999954, 0xCCCCCC};

uint32_t HlsToRgb(int h, int l, int s) {
    // Sixel's HLS: hue in degrees with blue at 0, lightness and saturation in percent.
    const double hue = std::fmod(h + 240, 360) / 360.0, light = l / 100.0, sat = s / 100.0;
    auto channel = [&](double t) {
        const double q = light < 0.5 ? light * (1 + sat) : light + sat - light * sat, p = 2 * light - q;
        if (t < 0) t += 1;
        if (t > 1) t -= 1;
        if (t < 1.0 / 6) return p + (q - p) * 6 * t;
        if (t < 0.5) return q;
        if (t < 2.0 / 3) return p + (q - p) * (2.0 / 3 - t) * 6;
        return p;
    };
    auto byte = [](double v) { return static_cast<uint32_t>(std::lround(std::clamp(v, 0.0, 1.0) * 255)); };
    return (byte(channel(hue + 1.0 / 3)) << 16) | (byte(channel(hue)) << 8) | byte(channel(hue - 1.0 / 3));
}

}  // namespace

bool Base64Decode(const std::string& in, std::string& out) {
    out.clear();
    out.reserve(in.size() * 3 / 4);
    uint32_t acc = 0;
    int bits = 0;
    for (char c : in) {
        int v;
        if (c >= 'A' && c <= 'Z') v = c - 'A';
        else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
        else if (c >= '0' && c <= '9') v = c - '0' + 52;
        else if (c == '+' || c == '-') v = 62;
        else if (c == '/' || c == '_') v = 63;
        else if (c == '=' || c == '\r' || c == '\n' || c == ' ') continue;
        else return false;
        acc = (acc << 6) | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<char>((acc >> bits) & 0xFF));
        }
    }
    return true;
}

bool ImageFileSize(const std::string& d, int& width, int& height) {
    width = height = 0;
    if (d.size() >= 24 && d.compare(0, 8, "\x89PNG\r\n\x1a\n") == 0) {
        width = static_cast<int>(Be32(d, 16));
        height = static_cast<int>(Be32(d, 20));
    } else if (d.size() >= 10 && (d.compare(0, 6, "GIF87a") == 0 || d.compare(0, 6, "GIF89a") == 0)) {
        width = static_cast<int>(Le16(d, 6));
        height = static_cast<int>(Le16(d, 8));
    } else if (d.size() >= 26 && d[0] == 'B' && d[1] == 'M') {
        width = static_cast<int>(Le16(d, 18) | (Le16(d, 20) << 16));
        height = std::abs(static_cast<int>(Le16(d, 22) | (Le16(d, 24) << 16)));
    } else if (d.size() >= 4 && static_cast<unsigned char>(d[0]) == 0xFF && static_cast<unsigned char>(d[1]) == 0xD8) {
        // JPEG: the first start-of-frame marker holds the size.
        size_t at = 2;
        while (at + 9 < d.size()) {
            if (static_cast<unsigned char>(d[at]) != 0xFF) return false;
            const unsigned char marker = static_cast<unsigned char>(d[at + 1]);
            if (marker == 0xD8 || (marker >= 0xD0 && marker <= 0xD7) || marker == 0x01) {
                at += 2;
                continue;
            }
            const size_t length = Be16(d, at + 2);
            if (marker >= 0xC0 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC) {
                height = static_cast<int>(Be16(d, at + 5));
                width = static_cast<int>(Be16(d, at + 7));
                break;
            }
            at += 2 + length;
        }
    }
    return width > 0 && height > 0 && width <= kMaxSide && height <= kMaxSide &&
           static_cast<size_t>(width) * static_cast<size_t>(height) <= kMaxFilePixels;
}

bool ParseITermFile(const std::string& osc, ITermFile& out) {
    // "1337;File=args:base64" (the leading "1337;" may already be gone).
    std::string s = osc.rfind("1337;", 0) == 0 ? osc.substr(5) : osc;
    if (s.rfind("File=", 0) != 0) return false;
    const size_t colon = s.find(':');
    if (colon == std::string::npos) return false;
    out.args.clear();
    const std::string args = s.substr(5, colon - 5);
    size_t start = 0;
    while (start <= args.size()) {
        const size_t end = args.find(';', start);
        const std::string part = args.substr(start, end == std::string::npos ? std::string::npos : end - start);
        const size_t eq = part.find('=');
        if (eq != std::string::npos) out.args[part.substr(0, eq)] = part.substr(eq + 1);
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return Base64Decode(s.substr(colon + 1), out.data) && !out.data.empty();
}

void FitImage(int pixelWidth, int pixelHeight, const std::string& width, const std::string& height, bool preserveAspect,
              int cols, int rows, float cellWidth, float cellHeight, float& outWidth, float& outHeight) {
    const float termW = static_cast<float>(cols) * cellWidth, termH = static_cast<float>(rows) * cellHeight;
    // A side given as cells, pixels or a share of the terminal; 0 for "auto".
    auto side = [](const std::string& spec, float cell, float whole) -> float {
        if (spec.empty() || spec == "auto") return 0.0f;
        const float n = static_cast<float>(std::min(std::atof(spec.c_str()), 1e6));
        if (!(n > 0)) return 0.0f;
        if (spec.size() > 2 && spec.compare(spec.size() - 2, 2, "px") == 0) return n;
        if (spec.back() == '%') return whole * n / 100.0f;
        return n * cell;
    };
    float w = side(width, cellWidth, termW), h = side(height, cellHeight, termH);
    const float aspect = static_cast<float>(pixelWidth) / static_cast<float>(std::max(1, pixelHeight));
    if (w == 0 && h == 0) {
        w = static_cast<float>(pixelWidth);
        h = static_cast<float>(pixelHeight);
    } else if (w == 0) {
        w = h * aspect;
    } else if (h == 0) {
        h = w / aspect;
    } else if (preserveAspect) {
        // Inside the box given, as big as fits.
        if (w / h > aspect) w = h * aspect;
        else h = w / aspect;
    }
    if (w > termW && termW > 0) {
        h = h * termW / w;
        w = termW;
    }
    if (const float most = cellHeight * kMaxRows; h > most && most > 0) {
        w = w * most / h;
        h = most;
    }
    outWidth = std::max(1.0f, w);
    outHeight = std::max(1.0f, h);
}

bool DecodeSixel(const std::string& data, bool transparent, uint32_t background, std::vector<uint32_t>& pixels,
                 int& width, int& height) {
    uint32_t palette[256];
    for (int i = 0; i < 256; ++i) palette[i] = 0xFF000000u | kSixelPalette[i % 16];
    // First the size the raster attributes give, if any; otherwise found as it is drawn.
    int declaredW = 0, declaredH = 0;
    std::vector<uint32_t> canvas;  // grown as needed
    int canvasW = 0, canvasH = 0, usedW = 0, usedH = 0;
    auto grow = [&](int needW, int needH) -> bool {
        if (needW <= canvasW && needH <= canvasH) return true;
        const int newW = std::min(kMaxSide, std::max(needW, canvasW * 2 + 64));
        const int newH = std::min(kMaxSide, std::max(needH, canvasH * 2 + 6));
        if (needW > newW || needH > newH || static_cast<size_t>(newW) * static_cast<size_t>(newH) > kMaxPixels) return false;
        std::vector<uint32_t> next(static_cast<size_t>(newW) * static_cast<size_t>(newH), 0);
        for (int y = 0; y < canvasH; ++y)
            std::copy(canvas.begin() + static_cast<ptrdiff_t>(y) * canvasW, canvas.begin() + static_cast<ptrdiff_t>(y + 1) * canvasW,
                      next.begin() + static_cast<ptrdiff_t>(y) * newW);
        canvas.swap(next);
        canvasW = newW;
        canvasH = newH;
        return true;
    };
    int x = 0, band = 0, color = 0;
    size_t i = 0;
    auto number = [&]() {
        int n = 0;
        bool any = false;
        while (i < data.size() && data[i] >= '0' && data[i] <= '9') {
            if (n < 100000) n = n * 10 + (data[i] - '0');
            ++i;
            any = true;
        }
        return any ? n : -1;
    };
    while (i < data.size()) {
        const char c = data[i];
        if (c == '"') {  // raster attributes: Pan ; Pad ; Ph ; Pv
            ++i;
            int values[4] = {-1, -1, -1, -1};
            for (int k = 0; k < 4; ++k) {
                values[k] = number();
                if (i < data.size() && data[i] == ';') ++i;
                else break;
            }
            if (values[2] > 0 && values[3] > 0) {
                declaredW = std::min(values[2], kMaxSide);
                declaredH = std::min(values[3], kMaxSide);
                if (!grow(declaredW, declaredH)) return false;
            }
        } else if (c == '#') {  // colour: # n, or # n ; type ; a ; b ; c to define it
            ++i;
            const int n = number();
            if (n < 0) continue;
            color = n % 256;
            if (i < data.size() && data[i] == ';') {
                int v[4] = {0, 0, 0, 0};
                for (int k = 0; k < 4 && i < data.size() && data[i] == ';'; ++k) {
                    ++i;
                    v[k] = std::max(0, number());
                }
                if (v[0] == 2) {  // RGB in percent
                    auto byte = [](int p) { return static_cast<uint32_t>(std::min(100, p) * 255 / 100); };
                    palette[color] = 0xFF000000u | (byte(v[1]) << 16) | (byte(v[2]) << 8) | byte(v[3]);
                } else if (v[0] == 1) {
                    palette[color] = 0xFF000000u | HlsToRgb(v[1], v[2], v[3]);
                }
            }
        } else if (c == '$') {  // back to the start of the band
            ++i;
            x = 0;
        } else if (c == '-') {  // the next band, six pixels down
            ++i;
            x = 0;
            ++band;
        } else if (c == '!' || (c >= '?' && c <= '~')) {
            int repeat = 1;
            char sixel = c;
            if (c == '!') {
                ++i;
                repeat = std::max(1, number());
                if (i >= data.size()) break;
                sixel = data[i];
                if (sixel < '?' || sixel > '~') continue;
            }
            ++i;
            repeat = std::min(repeat, kMaxSide);
            const int bits = sixel - '?';
            if (x + repeat > kMaxSide) repeat = std::max(0, kMaxSide - x);
            if (bits && repeat > 0) {
                if (!grow(x + repeat, band * 6 + 6)) return false;
                for (int b = 0; b < 6; ++b) {
                    if (!(bits & (1 << b))) continue;
                    const int y = band * 6 + b;
                    uint32_t* row = canvas.data() + static_cast<size_t>(y) * static_cast<size_t>(canvasW);
                    std::fill(row + x, row + x + repeat, palette[color]);
                    usedH = std::max(usedH, y + 1);
                }
                usedW = std::max(usedW, x + repeat);
            }
            x += repeat;
        } else {
            ++i;  // anything else, such as line breaks in the data, is ignored
        }
    }
    width = std::max(usedW, declaredW);
    height = std::max(usedH, declaredH);
    if (width <= 0 || height <= 0) return false;
    grow(width, height);
    pixels.assign(static_cast<size_t>(width) * static_cast<size_t>(height), 0);
    const uint32_t bg = transparent ? 0u : (0xFF000000u | (background & 0xFFFFFF));
    for (int y = 0; y < height; ++y)
        for (int px = 0; px < width; ++px) {
            const uint32_t v = canvas[static_cast<size_t>(y) * static_cast<size_t>(canvasW) + static_cast<size_t>(px)];
            pixels[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(px)] = v ? v : bg;
        }
    return true;
}

}  // namespace tn
