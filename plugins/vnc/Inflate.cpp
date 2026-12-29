#include "Inflate.h"

namespace tn {

namespace {

constexpr uint16_t kLengthBase[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                      31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
constexpr uint8_t kLengthExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
constexpr uint16_t kDistanceBase[30] = {1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
                                        193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
constexpr uint8_t kDistanceExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
constexpr uint8_t kCodeLengthOrder[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};

}  // namespace

void Inflater::Reset() {
    bitBuffer_ = 0;
    bitCount_ = 0;
    headerRead_ = finished_ = failed_ = false;
    windowAt_ = windowFill_ = 0;
}

bool Inflater::Bits(int n, uint32_t& value) {
    while (bitCount_ < n) {
        if (at_ >= size_) return false;
        bitBuffer_ |= static_cast<uint32_t>(in_[at_++]) << bitCount_;
        bitCount_ += 8;
    }
    value = n == 0 ? 0 : bitBuffer_ & ((1u << n) - 1);
    bitBuffer_ >>= n;
    bitCount_ -= n;
    return true;
}

// Canonical Huffman codes, read a bit at a time (as zlib's puff does).
bool Inflater::Decode(const Huffman& h, int& symbol) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len <= 15; ++len) {
        uint32_t bit = 0;
        if (!Bits(1, bit)) return false;
        code |= static_cast<int>(bit);
        const int count = h.counts[len];
        if (code - count < first) {
            symbol = h.symbols[index + (code - first)];
            return true;
        }
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return false;  // no such code
}

bool Inflater::Build(Huffman& h, const uint8_t* lengths, int n) {
    for (uint16_t& c : h.counts) c = 0;
    for (int i = 0; i < n; ++i) ++h.counts[lengths[i]];
    h.counts[0] = 0;
    int left = 1;
    for (int len = 1; len <= 15; ++len) {
        left <<= 1;
        left -= h.counts[len];
        if (left < 0) return false;  // more codes than there is room for
    }
    uint16_t offsets[16] = {};
    for (int len = 1; len < 15; ++len) offsets[len + 1] = static_cast<uint16_t>(offsets[len] + h.counts[len]);
    for (int i = 0; i < n; ++i)
        if (lengths[i]) h.symbols[offsets[lengths[i]]++] = static_cast<uint16_t>(i);
    return true;
}

void Inflater::Put(uint8_t b, std::vector<uint8_t>& out) {
    out.push_back(b);
    window_[windowAt_] = b;
    windowAt_ = (windowAt_ + 1) & (window_.size() - 1);
    if (windowFill_ < window_.size()) ++windowFill_;
}

bool Inflater::Block(std::vector<uint8_t>& out, std::string& error) {
    uint32_t last = 0, type = 0;
    if (!Bits(1, last) || !Bits(2, type)) {
        error = "The compressed data ended in a block's header.";
        return false;
    }
    if (type == 0) {  // stored
        bitBuffer_ = 0;
        bitCount_ = 0;
        if (size_ - at_ < 4) {
            error = "The compressed data ended in a stored block.";
            return false;
        }
        const unsigned len = in_[at_] | in_[at_ + 1] << 8, nlen = in_[at_ + 2] | in_[at_ + 3] << 8;
        at_ += 4;
        if ((len ^ 0xFFFF) != nlen) {
            error = "A stored block's length doesn't match its check.";
            return false;
        }
        if (size_ - at_ < len) {
            error = "The compressed data ended in a stored block.";
            return false;
        }
        if (out.size() > most_) {
            error = "The compressed data holds more than it should.";
            return false;
        }
        for (unsigned i = 0; i < len; ++i) Put(in_[at_ + i], out);
        at_ += len;
        if (last) finished_ = true;
        return true;
    }
    Huffman lengthCodes, distanceCodes;
    if (type == 1) {  // fixed codes
        struct Fixed {
            Huffman lengths, distances;
        };
        static const Fixed fixed = [] {  // once, whichever thread is first
            Fixed f;
            uint8_t l[288];
            for (int i = 0; i < 144; ++i) l[i] = 8;
            for (int i = 144; i < 256; ++i) l[i] = 9;
            for (int i = 256; i < 280; ++i) l[i] = 7;
            for (int i = 280; i < 288; ++i) l[i] = 8;
            Build(f.lengths, l, 288);
            uint8_t d[30];
            for (uint8_t& x : d) x = 5;
            Build(f.distances, d, 30);
            return f;
        }();
        lengthCodes = fixed.lengths;
        distanceCodes = fixed.distances;
    } else if (type == 2) {  // codes given in the block
        uint32_t hlit = 0, hdist = 0, hclen = 0;
        if (!Bits(5, hlit) || !Bits(5, hdist) || !Bits(4, hclen)) {
            error = "The compressed data ended in a block's codes.";
            return false;
        }
        hlit += 257;
        hdist += 1;
        hclen += 4;
        if (hlit > 286 || hdist > 30) {
            error = "A block has too many codes.";
            return false;
        }
        uint8_t clen[19] = {};
        for (uint32_t i = 0; i < hclen; ++i) {
            uint32_t v = 0;
            if (!Bits(3, v)) {
                error = "The compressed data ended in a block's codes.";
                return false;
            }
            clen[kCodeLengthOrder[i]] = static_cast<uint8_t>(v);
        }
        Huffman codeLengths;
        if (!Build(codeLengths, clen, 19)) {
            error = "A block's code lengths are invalid.";
            return false;
        }
        uint8_t lengths[320] = {};
        uint32_t i = 0;
        while (i < hlit + hdist) {
            int symbol = 0;
            if (!Decode(codeLengths, symbol)) {
                error = "A block's code lengths are invalid.";
                return false;
            }
            if (symbol < 16) {
                lengths[i++] = static_cast<uint8_t>(symbol);
                continue;
            }
            uint32_t repeat = 0;
            uint8_t value = 0;
            if (symbol == 16) {
                if (i == 0 || !Bits(2, repeat)) {
                    error = "A block's code lengths are invalid.";
                    return false;
                }
                value = lengths[i - 1];
                repeat += 3;
            } else if (symbol == 17) {
                if (!Bits(3, repeat)) {
                    error = "The compressed data ended in a block's codes.";
                    return false;
                }
                repeat += 3;
            } else {
                if (!Bits(7, repeat)) {
                    error = "The compressed data ended in a block's codes.";
                    return false;
                }
                repeat += 11;
            }
            if (i + repeat > hlit + hdist) {
                error = "A block's code lengths run past their end.";
                return false;
            }
            while (repeat--) lengths[i++] = value;
        }
        if (lengths[256] == 0 || !Build(lengthCodes, lengths, static_cast<int>(hlit)) ||
            !Build(distanceCodes, lengths + hlit, static_cast<int>(hdist))) {
            error = "A block's codes are invalid.";
            return false;
        }
    } else {
        error = "The compressed data has a block of an unknown type.";
        return false;
    }

    for (;;) {
        if (out.size() > most_) {
            error = "The compressed data holds more than it should.";
            return false;
        }
        int symbol = 0;
        if (!Decode(lengthCodes, symbol)) {
            error = "The compressed data ended in a block, or has a code that isn't defined.";
            return false;
        }
        if (symbol < 256) {
            Put(static_cast<uint8_t>(symbol), out);
            continue;
        }
        if (symbol == 256) break;
        symbol -= 257;
        if (symbol >= 29) {
            error = "The compressed data has a length that isn't defined.";
            return false;
        }
        uint32_t extra = 0;
        if (!Bits(kLengthExtra[symbol], extra)) {
            error = "The compressed data ended in a block.";
            return false;
        }
        const unsigned length = kLengthBase[symbol] + extra;
        int dsymbol = 0;
        if (!Decode(distanceCodes, dsymbol) || dsymbol >= 30 || !Bits(kDistanceExtra[dsymbol], extra)) {
            error = "The compressed data has a distance that isn't defined.";
            return false;
        }
        const size_t distance = kDistanceBase[dsymbol] + extra;
        if (distance > windowFill_) {
            error = "The compressed data refers back further than it has gone.";
            return false;
        }
        for (unsigned k = 0; k < length; ++k)
            Put(window_[(windowAt_ - distance) & (window_.size() - 1)], out);
    }
    if (last) finished_ = true;
    return true;
}

bool Inflater::Feed(const uint8_t* data, size_t size, std::vector<uint8_t>& out, std::string& error, size_t most) {
    if (failed_) {
        error = "The compressed stream had already failed.";
        return false;
    }
    in_ = data;
    size_ = size;
    at_ = 0;
    most_ = most;
    if (!headerRead_ && size_ > 0) {
        if (size_ < 2) {
            error = "The compressed stream's header is cut short.";
            failed_ = true;
            return false;
        }
        const unsigned cmf = in_[0], flg = in_[1];
        if ((cmf & 0x0F) != 8 || (cmf >> 4) > 7 || (cmf * 256 + flg) % 31 != 0 || (flg & 0x20)) {
            error = "The compressed stream's header isn't zlib's.";
            failed_ = true;
            return false;
        }
        at_ = 2;
        headerRead_ = true;
    }
    while (!finished_ && at_ < size_) {
        if (!Block(out, error)) {
            failed_ = true;
            return false;
        }
    }
    in_ = nullptr;
    return true;
}

}  // namespace tn
