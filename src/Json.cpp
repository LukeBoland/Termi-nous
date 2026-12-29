#include "Json.h"

#include <charconv>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>

#include "Utf.h"

namespace tn {

namespace {
const Json& NullJson() {
    static const Json kNull;
    return kNull;
}
}  // namespace

class JsonParser {
public:
    explicit JsonParser(const std::string& s) : s_(s) {}

    bool ParseDocument(Json& out, std::string* err) {
        bool ok = ParseValue(out, 0);
        if (ok) {
            SkipWs();
            if (pos_ != s_.size()) ok = Fail("unexpected trailing characters");
        }
        if (!ok && err) *err = error_ + " at offset " + std::to_string(pos_);
        return ok;
    }

private:
    bool Fail(const char* msg) {
        if (error_.empty()) error_ = msg;
        return false;
    }

    void SkipWs() {
        while (pos_ < s_.size()) {
            char c = s_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++pos_;
            } else if (c == '/' && pos_ + 1 < s_.size() && s_[pos_ + 1] == '/') {
                while (pos_ < s_.size() && s_[pos_] != '\n') ++pos_;
            } else if (c == '/' && pos_ + 1 < s_.size() && s_[pos_ + 1] == '*') {
                size_t end = s_.find("*/", pos_ + 2);
                pos_ = (end == std::string::npos) ? s_.size() : end + 2;
            } else {
                break;
            }
        }
    }

    bool ParseValue(Json& out, int depth) {
        if (depth > 200) return Fail("nesting too deep");
        SkipWs();
        if (pos_ >= s_.size()) return Fail("unexpected end of input");
        char c = s_[pos_];
        if (c == '{') return ParseObject(out, depth);
        if (c == '[') return ParseArray(out, depth);
        if (c == '"') {
            std::string str;
            if (!ParseString(str)) return false;
            out = Json(std::move(str));
            return true;
        }
        if (s_.compare(pos_, 4, "true") == 0) { pos_ += 4; out = Json(true); return true; }
        if (s_.compare(pos_, 5, "false") == 0) { pos_ += 5; out = Json(false); return true; }
        if (s_.compare(pos_, 4, "null") == 0) { pos_ += 4; out = Json(); return true; }
        if (c == '-' || (c >= '0' && c <= '9')) {
            const char* start = s_.data() + pos_;
            double d = 0;
            const auto [end, ec] = std::from_chars(start, s_.data() + s_.size(), d);  // whatever the locale
            if (end == start || ec == std::errc::invalid_argument) return Fail("invalid number");
            if (ec != std::errc() || !std::isfinite(d)) return Fail("the number is too large or too small");
            pos_ += static_cast<size_t>(end - start);
            out = Json(d);
            return true;
        }
        return Fail("unexpected character");
    }

    static int Hex(char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }

    bool ParseHex4(unsigned& v) {
        if (pos_ + 4 > s_.size()) return Fail("bad unicode escape");
        v = 0;
        for (int i = 0; i < 4; ++i) {
            int h = Hex(s_[pos_++]);
            if (h < 0) return Fail("bad unicode escape");
            v = (v << 4) | static_cast<unsigned>(h);
        }
        return true;
    }

    bool ParseString(std::string& out) {
        ++pos_;  // opening quote
        while (pos_ < s_.size()) {
            char c = s_[pos_++];
            if (c == '"') return true;
            if (c != '\\') { out += c; continue; }
            if (pos_ >= s_.size()) break;
            char e = s_[pos_++];
            switch (e) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    unsigned cp = 0;
                    if (!ParseHex4(cp)) return false;
                    if (cp >= 0xD800 && cp <= 0xDBFF && pos_ + 1 < s_.size() && s_[pos_] == '\\' && s_[pos_ + 1] == 'u') {
                        pos_ += 2;
                        unsigned lo = 0;
                        if (!ParseHex4(lo)) return false;
                        if (lo >= 0xDC00 && lo <= 0xDFFF) {
                            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        } else {
                            pos_ -= 6;  // a character of its own, after half of one
                        }
                    }
                    AppendUtf8(out, cp >= 0xD800 && cp <= 0xDFFF ? U'\uFFFD' : static_cast<char32_t>(cp));
                    break;
                }
                default: return Fail("bad escape");
            }
        }
        return Fail("unterminated string");
    }

    bool ParseArray(Json& out, int depth) {
        ++pos_;
        out = Json::MakeArray();
        for (;;) {
            SkipWs();
            if (pos_ >= s_.size()) return Fail("unterminated array");
            if (s_[pos_] == ']') { ++pos_; return true; }
            Json v;
            if (!ParseValue(v, depth + 1)) return false;
            out.push(std::move(v));
            SkipWs();
            if (pos_ < s_.size() && s_[pos_] == ',') { ++pos_; continue; }
            if (pos_ < s_.size() && s_[pos_] == ']') { ++pos_; return true; }
            return Fail("expected , or ]");
        }
    }

    bool ParseObject(Json& out, int depth) {
        ++pos_;
        out = Json::MakeObject();
        std::unique_ptr<std::map<std::string, size_t>> places;  // of the names, once looking along them all takes too long
        for (;;) {
            SkipWs();
            if (pos_ >= s_.size()) return Fail("unterminated object");
            if (s_[pos_] == '}') { ++pos_; return true; }
            if (s_[pos_] != '"') return Fail("expected key string");
            std::string key;
            if (!ParseString(key)) return false;
            SkipWs();
            if (pos_ >= s_.size() || s_[pos_] != ':') return Fail("expected :");
            ++pos_;
            Json v;
            if (!ParseValue(v, depth + 1)) return false;
            if (out.keys_.size() < 64) {
                out.set(key, std::move(v));
            } else {
                if (!places) {
                    places = std::make_unique<std::map<std::string, size_t>>();
                    for (size_t i = 0; i < out.keys_.size(); ++i) places->emplace(out.keys_[i], i);
                }
                const auto [place, isNew] = places->emplace(key, out.keys_.size());
                if (isNew) {
                    out.keys_.push_back(std::move(key));
                    out.values_.push_back(std::move(v));
                } else {
                    out.values_[place->second] = std::move(v);
                }
            }
            SkipWs();
            if (pos_ < s_.size() && s_[pos_] == ',') { ++pos_; continue; }
            if (pos_ < s_.size() && s_[pos_] == '}') { ++pos_; return true; }
            return Fail("expected , or }");
        }
    }

    const std::string& s_;
    size_t pos_ = 0;
    std::string error_;
};

namespace {
void EscapeString(std::string& out, const std::string& s) {
    out += '"';
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out += static_cast<char>(c);
                }
        }
    }
    out += '"';
}
}  // namespace

const Json& Json::operator[](const std::string& key) const {
    if (!isObject()) return NullJson();
    for (size_t i = 0; i < keys_.size(); ++i)
        if (keys_[i] == key) return values_[i];
    return NullJson();
}

bool Json::has(const std::string& key) const {
    if (!isObject()) return false;
    for (const auto& k : keys_)
        if (k == key) return true;
    return false;
}

Json& Json::set(const std::string& key, Json value) {
    if (!isObject()) { *this = MakeObject(); }
    for (size_t i = 0; i < keys_.size(); ++i) {
        if (keys_[i] == key) {
            values_[i] = std::move(value);
            return values_[i];
        }
    }
    keys_.push_back(key);
    values_.push_back(std::move(value));
    return values_.back();
}

const Json& Json::at(size_t i) const {
    if (!isArray() || i >= values_.size()) return NullJson();
    return values_[i];
}

void Json::push(Json value) {
    if (!isArray()) { *this = MakeArray(); }
    values_.push_back(std::move(value));
}

bool Json::Parse(const std::string& text, Json& out, std::string* error) {
    std::string src = text;
    // Strip UTF-8 BOM.
    if (src.size() >= 3 && static_cast<unsigned char>(src[0]) == 0xEF &&
        static_cast<unsigned char>(src[1]) == 0xBB && static_cast<unsigned char>(src[2]) == 0xBF)
        src.erase(0, 3);
    JsonParser p(src);
    return p.ParseDocument(out, error);
}

std::string Json::Dump(int indent) const {
    std::string out;
    DumpTo(out, indent, 0);
    return out;
}

void Json::DumpTo(std::string& out, int indent, int depth) const {
    auto newline = [&](int d) {
        if (indent <= 0) return;
        out += '\n';
        out.append(static_cast<size_t>(d * indent), ' ');
    };
    switch (type_) {
        case Type::Null: out += "null"; break;
        case Type::Bool: out += bool_ ? "true" : "false"; break;
        case Type::Number: {
            char buf[64];
            if (std::floor(num_) == num_ && std::fabs(num_) < 1e15) {
                std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(num_));
                out += buf;
            } else {
                // The shortest text that reads back as the same number: 62.3 rather than 62.299999999999997.
                auto [end, ec] = std::to_chars(buf, buf + sizeof(buf), num_);
                out.append(buf, ec == std::errc() ? end : buf);
            }
            break;
        }
        case Type::String: EscapeString(out, str_); break;
        case Type::Array:
            out += '[';
            for (size_t i = 0; i < values_.size(); ++i) {
                if (i) out += ',';
                newline(depth + 1);
                values_[i].DumpTo(out, indent, depth + 1);
            }
            if (!values_.empty()) newline(depth);
            out += ']';
            break;
        case Type::Object:
            out += '{';
            for (size_t i = 0; i < keys_.size(); ++i) {
                if (i) out += ',';
                newline(depth + 1);
                EscapeString(out, keys_[i]);
                out += indent > 0 ? ": " : ":";
                values_[i].DumpTo(out, indent, depth + 1);
            }
            if (!keys_.empty()) newline(depth);
            out += '}';
            break;
    }
}

}  // namespace tn
