// Inline images in the terminal: iTerm2's OSC 1337 File= and Sixel. What is here needs no Windows: base64, the size
// in an image file's header, the arguments of an OSC 1337, the size to show an image at, and Sixel decoding.
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace tn {

bool Base64Decode(const std::string& in, std::string& out);

// The pixel size written in a PNG, GIF, JPEG or BMP file's header. False if it isn't one of those.
bool ImageFileSize(const std::string& data, int& width, int& height);

// OSC 1337 ; File = key=value;... : base64. False if it isn't one.
struct ITermFile {
    std::map<std::string, std::string> args;  // name (base64), size, width, height, preserveAspectRatio, inline
    std::string data;                         // the file, decoded
};
bool ParseITermFile(const std::string& osc, ITermFile& out);

// How big to show an image of `pixelWidth` x `pixelHeight`, in device-independent pixels, from iTerm2's width and
// height ("auto", N cells, "Npx" or "N%"), on a terminal of `cols` x `rows` cells of `cellWidth` x `cellHeight`.
// Never wider than the terminal.
void FitImage(int pixelWidth, int pixelHeight, const std::string& width, const std::string& height, bool preserveAspect,
              int cols, int rows, float cellWidth, float cellHeight, float& outWidth, float& outHeight);

// Sixel data (what follows DCS P1;P2;P3 q), decoded to 0xAARRGGBB pixels. `transparent` leaves pixels that aren't
// drawn clear (P2 = 1), rather than the background colour. False if there is nothing to show.
bool DecodeSixel(const std::string& data, bool transparent, uint32_t background, std::vector<uint32_t>& pixels,
                 int& width, int& height);

}  // namespace tn
