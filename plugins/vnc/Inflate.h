// zlib decompression (RFC 1950 and 1951) for VNC's ZRLE: one stream for the whole connection, fed a piece at a time.
// ZRLE's servers end each piece with a sync flush, so a piece always holds whole deflate blocks; the last 32 KB of
// output are kept between pieces, as later pieces refer back into them.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace tn {

class Inflater {
public:
    // Decompresses one piece of the stream, appending to `out`. False with why if it isn't valid deflate data, after
    // which the stream can't be continued.
    bool Feed(const uint8_t* data, size_t size, std::vector<uint8_t>& out, std::string& error);
    void Reset();

private:
    struct Huffman {
        uint16_t counts[16] = {};
        uint16_t symbols[320] = {};
    };
    bool Bits(int n, uint32_t& value);
    bool Decode(const Huffman& h, int& symbol);
    static bool Build(Huffman& h, const uint8_t* lengths, int n);
    bool Block(std::vector<uint8_t>& out, std::string& error);
    void Put(uint8_t b, std::vector<uint8_t>& out);

    const uint8_t* in_ = nullptr;
    size_t size_ = 0, at_ = 0;
    uint32_t bitBuffer_ = 0;
    int bitCount_ = 0;
    bool headerRead_ = false, finished_ = false, failed_ = false;
    std::vector<uint8_t> window_ = std::vector<uint8_t>(32768);
    size_t windowAt_ = 0, windowFill_ = 0;
};

}  // namespace tn
